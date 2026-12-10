/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <sim/si_spice_service.h>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>

#include <fmt/format.h>

#include <wx/filename.h>
#include <wx/utils.h>

#include <json_common.h>
#include <kiface_ids.h>
#include <paths.h>
#include <progress_reporter.h>
#include <reporter.h>
#include <sim/kibis/kibis.h>
#include <sim/spice_simulator.h>


namespace
{

/// Notified by ngspice's background thread
class SI_STATE_LISTENER : public SIM_STATE_LISTENER
{
public:
    void OnSimStateChange( SIMULATOR* aObject, SIM_STATE aNewState ) override
    {
        std::lock_guard<std::mutex> lock( m_mutex );

        if( aNewState == SIM_IDLE )
            ++m_idleCount;

        m_cv.notify_all();
    }

    /// Wait (at most aTimeout) for a SIM_IDLE notification
    void WaitIdle( std::chrono::milliseconds aTimeout )
    {
        std::unique_lock<std::mutex> lock( m_mutex );
        m_cv.wait_for( lock, aTimeout,
                       [&]()
                       {
                           return m_idleCount > 0;
                       } );
    }

private:
    std::mutex              m_mutex;
    std::condition_variable m_cv;
    int                     m_idleCount = 0;
};


/// Thread-safe: ngspice reports from its background thread
class SI_LOG_REPORTER : public REPORTER
{
public:
    REPORTER& Report( const wxString& aText, SEVERITY aSeverity = RPT_SEVERITY_UNDEFINED ) override
    {
        std::lock_guard<std::mutex> lock( m_mutex );
        m_text << aText << wxT( "\n" );
        return *this;
    }

    bool HasMessage() const override
    {
        std::lock_guard<std::mutex> lock( m_mutex );
        return !m_text.IsEmpty();
    }

    std::string Text() const
    {
        std::lock_guard<std::mutex> lock( m_mutex );
        return std::string( m_text.ToUTF8() );
    }

private:
    mutable std::mutex m_mutex;
    wxString           m_text;
};


/**
 * Borrows the simulator for one SI run: installs its own reporter and listener and remembers
 * eeschema's (and the current plot, and the circuit it loaded); on exit waits for the run's last
 * callback, then puts eeschema's back, also when unwinding.  The circuit matters: eeschema's
 * tuners and multi-run steps rerun it without loading it again.
 */
class SI_SIM_GUARD
{
public:
    explicit SI_SIM_GUARD( SPICE_SIMULATOR& aSim ) :
            m_sim( aSim ),
            m_oldReporter( aSim.GetReporter() ),
            m_oldListener( aSim.GetSimStateListener() ),
            m_oldPlot( aSim.CurrentPlotName() ),
            m_oldNetlist( aSim.GetNetlist() )
    {
        m_sim.SetReporter( &m_reporter );
        m_sim.SetSimStateListener( &m_listener );
    }

    ~SI_SIM_GUARD()
    {
        if( m_ran )
            m_listener.WaitIdle( std::chrono::milliseconds( 1000 ) );

        // LoadNetlist replaced eeschema's circuit (its plots stay); load it again
        if( !m_oldNetlist.empty() && m_sim.GetNetlist() != m_oldNetlist && !m_sim.IsRunning() )
            m_sim.LoadNetlist( m_oldNetlist );

        m_sim.SetSimStateListener( m_oldListener );
        m_sim.SetReporter( m_oldReporter );
    }

    SI_SIM_GUARD( const SI_SIM_GUARD& ) = delete;
    SI_SIM_GUARD& operator=( const SI_SIM_GUARD& ) = delete;

    void            SetRan() { m_ran = true; }
    const wxString& OldPlot() const { return m_oldPlot; }
    std::string     Log() const { return m_reporter.Text(); }
    REPORTER&       Reporter() { return m_reporter; }

private:
    SPICE_SIMULATOR&    m_sim;
    REPORTER*           m_oldReporter;
    SIM_STATE_LISTENER* m_oldListener;
    wxString            m_oldPlot;
    std::string         m_oldNetlist;
    SI_LOG_REPORTER     m_reporter;
    SI_STATE_LISTENER   m_listener;
    bool                m_ran = false;
};


bool respond( nlohmann::json& aOut, std::string& aResponse, const std::string& aError, const std::string& aMessage )
{
    aOut["ok"] = aError.empty();
    aOut["error"] = aError;
    aOut["message"] = aMessage;
    aResponse = aOut.dump();
    return aError.empty();
}

} // namespace


bool SiSpiceRun( const std::string& aRequestJson, std::string& aResponseJson, PROGRESS_REPORTER* aProgress )
{
    nlohmann::json out = { { "ok", false },       { "error", "" },        { "message", "" },
                           { "log", "" },         { "time", nlohmann::json::array() },
                           { "vectors", nlohmann::json::object() } };

    std::string              netlist;
    std::vector<std::string> vectors;
    double                   timeout = 60.0;
    double                   tStop = 0.0;

    try
    {
        nlohmann::json request = nlohmann::json::parse( aRequestJson );
        netlist = request.at( "netlist" ).get<std::string>();
        vectors = request.value( "vectors", std::vector<std::string>() );
        timeout = request.value( "timeout_s", 60.0 );
        tStop = request.value( "tstop_s", 0.0 );
    }
    catch( const std::exception& e )
    {
        return respond( out, aResponseJson, "netlist", std::string( "Bad request: " ) + e.what() );
    }

    std::shared_ptr<SPICE_SIMULATOR> sim = SIMULATOR::CreateInstance( "ngspice" );

    if( !sim )
        return respond( out, aResponseJson, "no_simulator", "ngspice could not be loaded." );

    std::unique_lock<std::mutex> lock( sim->GetMutex(), std::try_to_lock );

    if( !lock.owns_lock() || sim->IsRunning() )
        return respond( out, aResponseJson, "busy", "The simulator is running." );

    std::string error, message;

    {
        SI_SIM_GUARD guard( *sim );

        if( !sim->LoadNetlist( netlist ) )
        {
            out["log"] = guard.Log();
            return respond( out, aResponseJson, "netlist", "ngspice rejected the netlist." );
        }

        guard.SetRan();
        sim->Run();

        auto start = std::chrono::steady_clock::now();

        do
        {
            wxMilliSleep( 20 );

            double elapsed = std::chrono::duration<double>( std::chrono::steady_clock::now() - start ).count();

            if( aProgress && !aProgress->KeepRefreshing() )
                error = "cancelled";
            else if( elapsed > timeout )
                error = "timeout";

            if( !error.empty() )
            {
                sim->Stop();

                // bg_halt returns at once; give the background thread time to stop
                for( int i = 0; i < 250 && sim->IsRunning(); ++i )
                    wxMilliSleep( 20 );

                message = error == "timeout" ? "The simulation took longer than its time limit."
                                             : "The simulation was cancelled.";
                break;
            }
        } while( sim->IsRunning() );

        wxString newPlot = sim->CurrentPlotName();
        bool     havePlot = !newPlot.IsEmpty() && newPlot != guard.OldPlot() && newPlot != wxS( "const" );

        if( error.empty() && !havePlot )
        {
            error = "no_results";
            message = "ngspice produced no results.";
        }

        if( error.empty() )
        {
            std::vector<double> time = sim->GetRealVector( "time" );

            if( time.empty() )
            {
                error = "no_results";
                message = "ngspice produced no time vector.";
            }
            else if( tStop > 0 && time.back() < tStop * ( 1 - 1e-3 ) )
            {
                // ngspice gave up ("timestep too small") or was stopped: a partial wave would
                // measure as a result
                error = "incomplete";
                message = fmt::format( "The simulation stopped at {:.4g} ns of {:.4g} ns.", time.back() * 1e9,
                                       tStop * 1e9 );
            }

            for( const std::string& name : vectors )
            {
                if( !error.empty() )
                    break;

                std::vector<double> data = sim->GetRealVector( name );

                if( data.size() != time.size() )
                {
                    error = "no_results";
                    message = "ngspice produced no vector " + name + ".";
                    break;
                }

                out["vectors"][name] = std::move( data );
            }

            if( error.empty() )
                out["time"] = std::move( time );
            else
                out["vectors"] = nlohmann::json::object();
        }

        if( havePlot )
            sim->Command( "destroy " + std::string( newPlot.ToUTF8() ) );

        if( !guard.OldPlot().IsEmpty() && guard.OldPlot() != wxS( "const" ) )
            sim->Command( "setplot " + std::string( guard.OldPlot().ToUTF8() ) );

        out["log"] = guard.Log();
    }

    return respond( out, aResponseJson, error, message );
}


bool SiIbisSubckt( const std::string& aRequestJson, std::string& aResponseJson )
{
    nlohmann::json out = { { "ok", false },          { "error", "" },  { "message", "" },
                           { "subckt_name", "" },    { "subckt", "" }, { "pins", nlohmann::json::array() } };

    std::string file, component, pin, model, role, corner, cacheDir;
    bool        inverted = false;
    double      delay = 0, duration = 0;

    try
    {
        nlohmann::json request = nlohmann::json::parse( aRequestJson );
        file = request.at( "file" ).get<std::string>();
        component = request.at( "component" ).get<std::string>();
        pin = request.at( "pin" ).get<std::string>();
        model = request.value( "model", std::string() );
        role = request.value( "role", std::string( "driver" ) );
        corner = request.value( "corner", std::string( "typ" ) );
        inverted = request.value( "inverted", false );
        delay = request.value( "delay", 0.0 );
        duration = request.value( "duration", 100e-9 );
        cacheDir = request.value( "cache_dir", std::string() );
    }
    catch( const std::exception& e )
    {
        return respond( out, aResponseJson, "request", std::string( "Bad request: " ) + e.what() );
    }

    if( cacheDir.empty() )
    {
        wxFileName dir;
        dir.AssignDir( PATHS::GetUserCachePath() );
        dir.AppendDir( wxT( "ibis" ) );
        dir.Mkdir( wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL );
        cacheDir = std::string( dir.GetFullPath().ToUTF8() );
    }
    else if( cacheDir.back() != '/' && cacheDir.back() != '\\' )
    {
        cacheDir += (char) wxFileName::GetPathSeparator();
    }

    std::shared_ptr<SPICE_SIMULATOR> sim = SIMULATOR::CreateInstance( "ngspice" );

    if( !sim )
        return respond( out, aResponseJson, "no_simulator", "ngspice could not be loaded." );

    std::unique_lock<std::mutex> lock( sim->GetMutex(), std::try_to_lock );

    if( !lock.owns_lock() || sim->IsRunning() )
        return respond( out, aResponseJson, "busy", "The simulator is running." );

    SI_SIM_GUARD guard( *sim );
    std::string  error, message;
    std::string  name, text;

    auto fail = [&]( const wxString& aMessage )
    {
        error = "ibis";
        message = std::string( aMessage.ToUTF8() );
    };

    try
    {
        KIBIS kibis( file, &guard.Reporter() );
        kibis.m_cacheDir = cacheDir;

        KIBIS_COMPONENT* kcomp = kibis.m_valid ? kibis.GetComponent( component ) : nullptr;
        KIBIS_PIN*       kpin = kcomp ? kcomp->GetPin( pin ) : nullptr;

        if( model.empty() && kpin && !kpin->m_models.empty() && kpin->m_models.front() )
            model = kpin->m_models.front()->m_name;

        KIBIS_MODEL* kmodel = kpin ? kibis.GetModel( model ) : nullptr;

        if( !kibis.m_valid )
            fail( wxString::Format( wxS( "Invalid IBIS file '%s'." ), wxString::FromUTF8( file ) ) );
        else if( !kcomp || !kcomp->m_valid )
            fail( wxString::Format( wxS( "No IBIS component '%s' in '%s'." ), wxString::FromUTF8( component ),
                                    wxString::FromUTF8( file ) ) );
        else if( !kpin || !kpin->m_valid )
            fail( wxString::Format( wxS( "No IBIS pin '%s' in component '%s'." ), wxString::FromUTF8( pin ),
                                    wxString::FromUTF8( component ) ) );
        else if( !kmodel || !kmodel->m_valid )
            fail( wxString::Format( wxS( "No IBIS model '%s' for pin '%s'." ), wxString::FromUTF8( model ),
                                    wxString::FromUTF8( pin ) ) );

        if( error.empty() )
        {
            KIBIS_PARAMETER params;

            // KIBIS knows "MIN" and "MAX"; anything else is typical
            std::string kibisCorner = corner;

            for( char& ch : kibisCorner )
                ch = (char) std::toupper( (unsigned char) ch );

            for( IBIS_CORNER* c : { &params.m_Rpin, &params.m_Lpin, &params.m_Cpin, &params.m_Ccomp,
                                    &params.m_supply } )
            {
                params.SetCornerFromString( *c, kibisCorner );
            }

            // A SPICE name from the pin and the model, [A-Za-z0-9_], and a hash of everything else
            // that shapes the subcircuit: one netlist may hold the same pin at another corner, from
            // another file or (a driver) with other timing
            const std::string source = fmt::format( "{}\n{}\n{}\n{:.17g}\n{:.17g}", file, kibisCorner, role,
                                                    role == "driver" ? delay : 0.0,
                                                    role == "driver" ? duration : 0.0 );

            name = fmt::format( "ibis_{}_{}_{}_{}{}_{:08x}", component, pin, model,
                                role == "driver" ? "drv" : "rx", inverted ? "_inv" : "",
                                (uint32_t) std::hash<std::string>()( source ) );

            for( char& ch : name )
            {
                if( !std::isalnum( (unsigned char) ch ) )
                    ch = '_';
            }

            bool ok = false;

            if( role == "driver" )
            {
                KIBIS_WAVEFORM_RECTANGULAR wave( kibis );
                wave.m_ton = duration;
                wave.m_toff = duration;
                wave.m_delay = delay;
                wave.m_cycles = 1;
                wave.inverted = inverted;
                params.m_waveform = &wave;

                // KIBIS runs ngspice in the foreground (LoadNetlist), so there is no background
                // run for the guard to wait for
                ok = kpin->writeSpiceDriver( text, name, *kmodel, params );
                params.m_waveform = nullptr;
            }
            else
            {
                ok = kpin->writeSpiceDevice( text, name, *kmodel, params );
            }

            if( !ok || text.find( ".SUBCKT" ) == std::string::npos )
                fail( wxString::Format( wxS( "KIBIS could not model pin '%s' with '%s'.\n%s" ),
                                        wxString::FromUTF8( pin ), wxString::FromUTF8( model ),
                                        wxString::FromUTF8( guard.Log() ) ) );
        }
    }
    catch( const std::exception& e )
    {
        fail( wxString::Format( wxS( "KIBIS failed: %s" ), wxString::FromUTF8( e.what() ) ) );
    }

    // KIBIS's own runs leave plots behind; put eeschema's current plot back
    wxString newPlot = sim->CurrentPlotName();

    if( !newPlot.IsEmpty() && newPlot != guard.OldPlot() && newPlot != wxS( "const" ) )
        sim->Command( "destroy " + std::string( newPlot.ToUTF8() ) );

    if( !guard.OldPlot().IsEmpty() && guard.OldPlot() != wxS( "const" ) )
        sim->Command( "setplot " + std::string( guard.OldPlot().ToUTF8() ) );

    if( error.empty() )
    {
        out["subckt_name"] = name;
        out["subckt"] = text;
        out["pins"] = { "GND", "PIN" };
    }

    return respond( out, aResponseJson, error, message );
}


void* SiKifaceAddress( int aDataId )
{
    switch( aDataId )
    {
    case KIFACE_SI_SPICE_RUN:    return reinterpret_cast<void*>( &SiSpiceRun );
    case KIFACE_SI_IBIS_SUBCKT:  return reinterpret_cast<void*>( &SiIbisSubckt );
    default: return nullptr;
    }
}
