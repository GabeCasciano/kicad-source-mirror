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
 * kicad-custom SI reflection analysis: IBIS driver and receiver subcircuits from KIBIS, for pcbnew.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <cmath>
#include <filesystem>
#include <set>

#include <json_common.h>

#include <sim/si_spice_service.h>
#include <si/si_circuit.h>
#include <si/si_models.h>
#include <si/si_netlist_writer.h>


namespace
{

std::string cacheDir()
{
    std::filesystem::path dir = std::filesystem::temp_directory_path() / "kicad_si_ibis_test";
    std::filesystem::create_directories( dir );
    return dir.string() + "/";
}


nlohmann::json request( const std::string& aPin, const std::string& aModel, const std::string& aRole )
{
    return { { "file", KI_TEST::GetEeschemaTestDataDir() + "/ibis_v1_1.ibs" },
             { "component", "Virtual" },
             { "pin", aPin },
             { "model", aModel },
             { "role", aRole },
             { "corner", "typ" },
             { "inverted", false },
             { "delay", 1e-9 },
             { "duration", 20e-9 },
             { "cache_dir", cacheDir() } };
}


nlohmann::json subckt( const nlohmann::json& aRequest )
{
    std::string response;
    SiIbisSubckt( aRequest.dump(), response );
    return nlohmann::json::parse( response );
}

} // namespace


BOOST_AUTO_TEST_SUITE( SiIbis )


BOOST_AUTO_TEST_CASE( DriverSubckt )
{
    nlohmann::json r = subckt( request( "4", "Output", "driver" ) );

    BOOST_REQUIRE_MESSAGE( r.at( "ok" ).get<bool>(), r.dump() );
    const std::string text = r.at( "subckt" ).get<std::string>();
    const std::string name = r.at( "subckt_name" ).get<std::string>();

    BOOST_CHECK( !name.empty() );
    BOOST_CHECK( text.find( ".SUBCKT" ) != std::string::npos );
    BOOST_CHECK( text.find( name ) != std::string::npos );
    BOOST_CHECK( r.at( "pins" ) == nlohmann::json( { "GND", "PIN" } ) );
}


BOOST_AUTO_TEST_CASE( ReceiverSubckt )
{
    nlohmann::json r = subckt( request( "3", "Input", "receiver" ) );

    BOOST_REQUIRE_MESSAGE( r.at( "ok" ).get<bool>(), r.dump() );
    BOOST_CHECK( r.at( "subckt" ).get<std::string>().find( ".SUBCKT" ) != std::string::npos );
}


BOOST_AUTO_TEST_CASE( PinModelIsTheDefault )
{
    nlohmann::json r = subckt( request( "4", "", "driver" ) );
    BOOST_CHECK_MESSAGE( r.at( "ok" ).get<bool>(), r.dump() );
}


BOOST_AUTO_TEST_CASE( UnknownPinFails )
{
    nlohmann::json r = subckt( request( "99", "Output", "driver" ) );

    BOOST_CHECK( !r.at( "ok" ).get<bool>() );
    BOOST_CHECK_MESSAGE( r.at( "message" ).get<std::string>().find( "99" ) != std::string::npos, r.dump() );

    nlohmann::json bad = request( "4", "Output", "driver" );
    bad["component"] = "Nope";
    r = subckt( bad );
    BOOST_CHECK( !r.at( "ok" ).get<bool>() );
    BOOST_CHECK( r.at( "message" ).get<std::string>().find( "Nope" ) != std::string::npos );

    bad = request( "4", "NoSuchModel", "driver" );
    r = subckt( bad );
    BOOST_CHECK( !r.at( "ok" ).get<bool>() );
    BOOST_CHECK( r.at( "message" ).get<std::string>().find( "NoSuchModel" ) != std::string::npos );
}


// One netlist can hold several IBIS endpoints: a subcircuit's name stands for all that went into it
BOOST_AUTO_TEST_CASE( NamesDifferBySource )
{
    nlohmann::json typ = request( "4", "Output", "driver" );

    nlohmann::json slow = typ;
    slow["corner"] = "min";

    nlohmann::json later = typ;
    later["delay"] = 2e-9;

    std::filesystem::path copy = std::filesystem::path( cacheDir() ) / "other_dir" / "ibis_v1_1.ibs";
    std::filesystem::create_directories( copy.parent_path() );
    std::filesystem::copy_file( typ["file"].get<std::string>(), copy,
                                std::filesystem::copy_options::overwrite_existing );

    nlohmann::json other = typ;
    other["file"] = copy.string();

    std::set<std::string> names;

    for( const nlohmann::json& req : { typ, slow, later, other } )
    {
        nlohmann::json r = subckt( req );
        BOOST_REQUIRE_MESSAGE( r.at( "ok" ).get<bool>(), r.dump() );
        names.insert( r.at( "subckt_name" ).get<std::string>() );
    }

    BOOST_CHECK_EQUAL( names.size(), 4u );
    BOOST_CHECK_EQUAL( subckt( typ ).at( "subckt_name" ).get<std::string>(),
                       subckt( typ ).at( "subckt_name" ).get<std::string>() );
}


// The corner chosen in the dialog ("typ", "min", "max") reaches KIBIS
BOOST_AUTO_TEST_CASE( CornerSelectsValues )
{
    auto body = []( const std::string& aCorner )
    {
        nlohmann::json req = request( "4", "Output", "driver" );
        req["corner"] = aCorner;

        nlohmann::json r = subckt( req );
        BOOST_REQUIRE_MESSAGE( r.at( "ok" ).get<bool>(), r.dump() );

        std::string text = r.at( "subckt" ).get<std::string>();
        std::string name = r.at( "subckt_name" ).get<std::string>();

        for( size_t at; ( at = text.find( name ) ) != std::string::npos; )
            text.replace( at, name.size(), "X" );

        return text;
    };

    BOOST_CHECK( body( "min" ) != body( "typ" ) );
    BOOST_CHECK( body( "max" ) != body( "min" ) );
    BOOST_CHECK( body( "min" ) == body( "MIN" ) );
}


BOOST_AUTO_TEST_CASE( DriverIntoMatchedLineIsMonotonic )
{
    nlohmann::json drv = subckt( request( "4", "Output", "driver" ) );
    BOOST_REQUIRE_MESSAGE( drv.at( "ok" ).get<bool>(), drv.dump() );

    // The driver → 50 ohm / 1 ns line → 50 ohm
    SI_CIRCUIT c;
    int        pin = c.AddNode( "drv" );
    int        load = c.AddNode( "load" );

    c.lines.push_back( { pin, load, SiRlgc( { 50.0, 1e-8, 0.0 } ), 0.1, "line" } );
    c.lumped.push_back( { SI_LUMPED::KIND::R, load, 0, 50.0, "load" } );
    c.subckts.push_back( { drv.at( "subckt_name" ).get<std::string>(), drv.at( "subckt" ).get<std::string>(),
                           { 0, pin }, "driver" } );
    c.probes = { load };
    c.tStop = 10e-9;
    c.tStep = 10e-12;

    nlohmann::json run = { { "netlist", SiWriteNetlist( c ) }, { "vectors", { "v(load)" } } };
    std::string    response;
    SiSpiceRun( run.dump(), response, nullptr );

    nlohmann::json r = nlohmann::json::parse( response );
    BOOST_REQUIRE_MESSAGE( r.at( "ok" ).get<bool>(), r.dump().substr( 0, 2000 ) );

    std::vector<double> t = r.at( "time" ).get<std::vector<double>>();
    std::vector<double> v = r.at( "vectors" ).at( "v(load)" ).get<std::vector<double>>();
    BOOST_REQUIRE( t.size() > 10 && t.size() == v.size() );

    auto at = [&]( double aT )
    {
        for( size_t i = 1; i < t.size(); ++i )
        {
            if( t[i] >= aT )
                return v[i - 1] + ( v[i] - v[i - 1] ) * ( aT - t[i - 1] ) / ( t[i] - t[i - 1] );
        }

        return v.back();
    };

    const double final = v.back();
    BOOST_CHECK_SMALL( at( 0.5e-9 ), 0.1 );
    BOOST_CHECK_GT( final, 0.1 );
    BOOST_CHECK_LE( final, 5.0 );

    bool   rising = false;
    double peak = -1e9;

    for( size_t i = 0; i < t.size(); ++i )
    {
        if( !rising && v[i] >= 0.1 * final )
            rising = true;

        if( !rising )
            continue;

        if( v[i] >= 0.9 * final )
            break;

        peak = std::max( peak, v[i] );
        BOOST_CHECK_GE( v[i], peak - 0.01 * final );
    }

    BOOST_CHECK( rising );
}


BOOST_AUTO_TEST_SUITE_END()
