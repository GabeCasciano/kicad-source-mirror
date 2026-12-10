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

/**
 * kicad-custom SI reflection analysis: the ngspice run service of the eeschema kiface, which
 * pcbnew calls.  It shares libngspice with eeschema's simulator and must leave its state alone.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include "si_test_sim.h"

#include <chrono>
#include <future>
#include <thread>

#include <json_common.h>
#include <kiface_ids.h>
#include <reporter.h>
#include <sim/ngspice.h>
#include <sim/si_spice_service.h>
#include <si/si_models.h>
#include <si/si_netlist_writer.h>


namespace
{

nlohmann::json request( const SI_CIRCUIT& aCircuit, double aTimeout = 60 )
{
    return { { "netlist", SiWriteNetlist( aCircuit ) },
             { "vectors", SiProbeVectors( aCircuit ) },
             { "timeout_s", aTimeout },
             { "tstop_s", aCircuit.tStop } };
}


nlohmann::json run( const nlohmann::json& aRequest )
{
    std::string response;
    SiSpiceRun( aRequest.dump(), response, nullptr );
    return nlohmann::json::parse( response );
}


class COUNTING_LISTENER : public SIM_STATE_LISTENER
{
public:
    void OnSimStateChange( SIMULATOR* aObject, SIM_STATE aNewState ) override { ++m_count; }

    std::atomic<int> m_count{ 0 };
};


/// Puts the simulator's reporter and listener back to none when a test ends
struct DETACH_ON_EXIT
{
    ~DETACH_ON_EXIT()
    {
        if( std::shared_ptr<SPICE_SIMULATOR> sim = SIMULATOR::CreateInstance( "ngspice" ) )
        {
            sim->SetSimStateListener( nullptr );
            sim->SetReporter( nullptr );
        }
    }
};

} // namespace


BOOST_AUTO_TEST_SUITE( SiSpiceService )


BOOST_AUTO_TEST_CASE( RunsTransient )
{
    SI_CIRCUIT     c = SiTestLineCircuit( 50, 50 );
    nlohmann::json r = run( request( c ) );

    BOOST_TEST_MESSAGE( r.value( "message", "" ) );
    BOOST_REQUIRE( r["ok"].get<bool>() );
    BOOST_CHECK_EQUAL( r["error"].get<std::string>(), "" );

    std::vector<double> time = r["time"].get<std::vector<double>>();
    std::vector<double> load = r["vectors"]["v(load)"].get<std::vector<double>>();

    BOOST_REQUIRE( !time.empty() );
    BOOST_CHECK_EQUAL( load.size(), time.size() );
    BOOST_CHECK_SMALL( load.back() - 0.5, 0.01 );
}


BOOST_AUTO_TEST_CASE( RejectsBadNetlist )
{
    nlohmann::json r = run( { { "netlist", "* bad\nQ1 a b\n.end\n" }, { "vectors", { "v(a)" } } } );

    BOOST_CHECK( !r["ok"].get<bool>() );
    std::string error = r["error"].get<std::string>();
    BOOST_CHECK_MESSAGE( error == "netlist" || error == "no_results", "error " << error );
    BOOST_CHECK( !r["log"].get<std::string>().empty() );
}


BOOST_AUTO_TEST_CASE( RefusesWhileBusy )
{
    std::shared_ptr<SPICE_SIMULATOR> sim = SIMULATOR::CreateInstance( "ngspice" );
    BOOST_REQUIRE( sim );

    // try_lock on a mutex this thread owns is undefined: hold it from another thread
    std::promise<void> locked, release;
    std::thread        holder(
            [&]()
            {
                std::lock_guard<std::mutex> lock( sim->GetMutex() );
                locked.set_value();
                release.get_future().wait();
            } );

    locked.get_future().wait();
    nlohmann::json r = run( request( SiTestLineCircuit( 50, 50 ) ) );
    release.set_value();
    holder.join();

    BOOST_CHECK( !r["ok"].get<bool>() );
    BOOST_CHECK_EQUAL( r["error"].get<std::string>(), "busy" );
}


BOOST_AUTO_TEST_CASE( LeavesOtherPlotsAndListener )
{
    DETACH_ON_EXIT detach;

    // eeschema's simulator has a result
    SiTestSimulateText( SiWriteNetlist( SiTestLineCircuit( 50, 25 ) ), { "load" } );

    std::shared_ptr<SPICE_SIMULATOR> sim = SIMULATOR::CreateInstance( "ngspice" );
    wxString                         plot = sim->CurrentPlotName();
    size_t                           length = sim->GetRealVector( "v(load)" ).size();
    BOOST_REQUIRE_GT( length, 0u );

    COUNTING_LISTENER  listener;
    WX_STRING_REPORTER reporter;
    sim->SetSimStateListener( &listener );
    sim->SetReporter( &reporter );

    nlohmann::json r = run( request( SiTestLineCircuit( 50, 100 ) ) );
    BOOST_CHECK( r["ok"].get<bool>() );

    std::this_thread::sleep_for( std::chrono::milliseconds( 200 ) );

    BOOST_CHECK_EQUAL( listener.m_count.load(), 0 );
    BOOST_CHECK( sim->GetSimStateListener() == &listener );
    BOOST_CHECK( sim->GetReporter() == &reporter );
    BOOST_CHECK_EQUAL( sim->CurrentPlotName(), plot );
    BOOST_CHECK_EQUAL( sim->GetRealVector( "v(load)" ).size(), length );
}


BOOST_AUTO_TEST_CASE( TimeoutStops )
{
    std::string netlist = SiWriteNetlist( SiTestLineCircuit( 50, 50 ) );
    size_t      tran = netlist.find( ".tran " );
    BOOST_REQUIRE( tran != std::string::npos );
    netlist.replace( tran, netlist.find( '\n', tran ) - tran, ".tran 1p 10u" );

    auto           start = std::chrono::steady_clock::now();
    nlohmann::json r = run( { { "netlist", netlist }, { "vectors", { "v(load)" } }, { "timeout_s", 0.5 } } );
    double         seconds = std::chrono::duration<double>( std::chrono::steady_clock::now() - start ).count();

    BOOST_CHECK( !r["ok"].get<bool>() );
    BOOST_CHECK_EQUAL( r["error"].get<std::string>(), "timeout" );
    BOOST_CHECK_LT( seconds, 5.0 );

    // the simulator is usable again
    nlohmann::json again = run( request( SiTestLineCircuit( 50, 50 ) ) );
    BOOST_CHECK( again["ok"].get<bool>() );
}


// A diff pair analysed again and again (here with the schematic simulator's compatibility mode
// left in the shared ngspice, as it is in KiCad) keeps simulating
BOOST_AUTO_TEST_CASE( CoupledLinesRunRepeatedly )
{
    DETACH_ON_EXIT                   detach;
    std::shared_ptr<SPICE_SIMULATOR> sim = SIMULATOR::CreateInstance( "ngspice" );
    BOOST_REQUIRE( sim );

    SI_CIRCUIT c;
    int        ap = c.AddNode( "ap" ), an = c.AddNode( "an" ), bp = c.AddNode( "bp" ), bn = c.AddNode( "bn" );

    c.coupled.push_back( { ap, an, bp, bn, SiMaxwell( { { 60, 6.0e-9 }, { 45, 5.6e-9 } } ), 0.1, "pair" } );
    c.sources.push_back( { ap, 0.0, 1.0, 0.0, 100e-12, 60, "" } );
    c.sources.push_back( { an, 0.0, 1.0, 0.0, 100e-12, 60, "" } );
    c.lumped.push_back( { SI_LUMPED::KIND::R, bp, 0, 60.0, "" } );
    c.lumped.push_back( { SI_LUMPED::KIND::R, bn, 0, 60.0, "" } );
    c.probes = { ap, an, bp, bn };
    c.tStep = 5e-12;
    c.tStop = 8e-9;

    sim->Command( "set ngbehavior=ps" );

    for( int i = 0; i < 3; ++i )
    {
        BOOST_TEST_CONTEXT( "run " << i )
        {
            nlohmann::json r = run( request( c ) );

            BOOST_CHECK_MESSAGE( r["ok"].get<bool>(), r["message"].get<std::string>() << "\n"
                                                                << r["log"].get<std::string>() );

            if( r["ok"].get<bool>() )
                BOOST_CHECK_SMALL( r["vectors"]["v(bp)"].back().get<double>() - 0.5, 0.01 );
        }
    }

    sim->Command( "unset ngbehavior" );
}


// A transient that ends before its stop time (ngspice gave up, or was stopped) is no result
BOOST_AUTO_TEST_CASE( IncompleteRunIsAnError )
{
    SI_CIRCUIT     c = SiTestLineCircuit( 50, 50 );
    nlohmann::json req = request( c );
    req["tstop_s"] = 2 * c.tStop;     // the netlist stops half way

    nlohmann::json r = run( req );
    BOOST_CHECK( !r["ok"].get<bool>() );
    BOOST_CHECK_EQUAL( r["error"].get<std::string>(), "incomplete" );
    BOOST_CHECK( r["time"].empty() );
    BOOST_CHECK( r["vectors"].empty() );

    BOOST_CHECK( run( request( c ) )["ok"].get<bool>() );
}


// eeschema's tuners and multi-run steps rerun the circuit it loaded, without loading it again
BOOST_AUTO_TEST_CASE( LeavesLoadedCircuit )
{
    DETACH_ON_EXIT                   detach;
    std::shared_ptr<SPICE_SIMULATOR> sim = SIMULATOR::CreateInstance( "ngspice" );
    BOOST_REQUIRE( sim );

    const std::string divider = "* schematic\nV1 in 0 DC 3\nR1 in out 2k\nR2 out 0 1k\n.op\n.end\n";
    BOOST_REQUIRE( sim->LoadNetlist( divider ) );

    BOOST_REQUIRE( run( request( SiTestLineCircuit( 50, 50 ) ) )["ok"].get<bool>() );
    BOOST_CHECK_EQUAL( sim->GetNetlist(), divider );

    BOOST_REQUIRE( sim->Run() );

    // bg_run: the background thread may not have started yet
    int waits = 0;

    do
    {
        std::this_thread::sleep_for( std::chrono::milliseconds( 20 ) );
    } while( sim->IsRunning() && ++waits < 250 );

    std::vector<double> out = sim->GetRealVector( "v(out)" );
    BOOST_REQUIRE_EQUAL( out.size(), 1u );
    BOOST_CHECK_CLOSE( out[0], 1.0, 1e-6 );
}


BOOST_AUTO_TEST_CASE( KifaceExportsEntryPoints )
{
    // eeschema's IfaceOrAddress() hands these ids to SiKifaceAddress() (qa_spice has a mock
    // Kiface(), so the dispatch is tested here)
    BOOST_CHECK( SiKifaceAddress( KIFACE_SI_SPICE_RUN ) == reinterpret_cast<void*>( &SiSpiceRun ) );
    BOOST_CHECK( SiKifaceAddress( KIFACE_SI_IBIS_SUBCKT ) == reinterpret_cast<void*>( &SiIbisSubckt ) );
    BOOST_CHECK( SiKifaceAddress( KIFACE_NETLIST_SCHEMATIC ) == nullptr );
}


BOOST_AUTO_TEST_SUITE_END()
