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
#include <mutex>

#include <wx/utils.h>

#include <json_common.h>
#include <kiface_ids.h>
#include <progress_reporter.h>
#include <reporter.h>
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
 * eeschema's (and the current plot); on exit waits for the run's last callback, then puts
 * eeschema's back, also when unwinding.
 */
class SI_SIM_GUARD
{
public:
    explicit SI_SIM_GUARD( SPICE_SIMULATOR& aSim ) :
            m_sim( aSim ),
            m_oldReporter( aSim.GetReporter() ),
            m_oldListener( aSim.GetSimStateListener() ),
            m_oldPlot( aSim.CurrentPlotName() )
    {
        m_sim.SetReporter( &m_reporter );
        m_sim.SetSimStateListener( &m_listener );
    }

    ~SI_SIM_GUARD()
    {
        if( m_ran )
            m_listener.WaitIdle( std::chrono::milliseconds( 1000 ) );

        m_sim.SetSimStateListener( m_oldListener );
        m_sim.SetReporter( m_oldReporter );
    }

    SI_SIM_GUARD( const SI_SIM_GUARD& ) = delete;
    SI_SIM_GUARD& operator=( const SI_SIM_GUARD& ) = delete;

    void            SetRan() { m_ran = true; }
    const wxString& OldPlot() const { return m_oldPlot; }
    std::string     Log() const { return m_reporter.Text(); }

private:
    SPICE_SIMULATOR&    m_sim;
    REPORTER*           m_oldReporter;
    SIM_STATE_LISTENER* m_oldListener;
    wxString            m_oldPlot;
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

    try
    {
        nlohmann::json request = nlohmann::json::parse( aRequestJson );
        netlist = request.at( "netlist" ).get<std::string>();
        vectors = request.value( "vectors", std::vector<std::string>() );
        timeout = request.value( "timeout_s", 60.0 );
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


void* SiKifaceAddress( int aDataId )
{
    switch( aDataId )
    {
    case KIFACE_SI_SPICE_RUN: return reinterpret_cast<void*>( &SiSpiceRun );
    default: return nullptr;
    }
}
