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
 * kicad-custom SI reflection analysis: pcbnew's side of the eeschema kiface's ngspice service.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <json_common.h>
#include <si/si_netlist_writer.h>
#include <si/si_spice_client.h>


BOOST_AUTO_TEST_SUITE( SiSpiceClient )


BOOST_AUTO_TEST_CASE( EncodeDecode )
{
    SI_CIRCUIT c;
    c.title = "client";
    int a = c.AddNode( "a" );
    int b = c.AddNode( "b" );
    c.lumped.push_back( { SI_LUMPED::KIND::R, a, b, 50.0, "" } );
    c.sources.push_back( { a, 0.0, 1.0, 0.0, 100e-12, 25.0, "" } );
    c.probes = { a, b };
    c.tStep = 1e-12;
    c.tStop = 1e-9;

    nlohmann::json request = nlohmann::json::parse( SiEncodeRunRequest( c, 60 ) );
    BOOST_CHECK_EQUAL( request["netlist"].get<std::string>(), SiWriteNetlist( c ) );
    BOOST_CHECK( request["vectors"].get<std::vector<std::string>>() == SiProbeVectors( c ) );
    BOOST_CHECK_EQUAL( request["timeout_s"].get<double>(), 60.0 );
    BOOST_REQUIRE( request.contains( "tstop_s" ) );    // the service checks the run got there
    BOOST_CHECK_EQUAL( request["tstop_s"].get<double>(), 1e-9 );

    SI_RUN_RESULT busy = SiDecodeRunResponse( R"({"ok":false,"error":"busy","message":"m","log":"l"})" );
    BOOST_CHECK( !busy.ok );
    BOOST_CHECK_EQUAL( busy.error, wxS( "busy" ) );
    BOOST_CHECK_EQUAL( busy.message, wxS( "m" ) );
    BOOST_CHECK_EQUAL( busy.log, wxS( "l" ) );

    SI_RUN_RESULT good = SiDecodeRunResponse(
            R"JSON({"ok":true,"error":"","message":"","log":"","time":[0,1e-12,2e-12],"vectors":{"v(a)":[0,0.5,1]}})JSON" );
    BOOST_CHECK( good.ok );
    BOOST_CHECK_EQUAL( good.time.size(), 3u );
    BOOST_REQUIRE_EQUAL( good.vectors.count( "v(a)" ), 1u );
    BOOST_CHECK_EQUAL( good.vectors["v(a)"][1], 0.5 );

    SI_RUN_RESULT garbage = SiDecodeRunResponse( "not json" );
    BOOST_CHECK( !garbage.ok );
    BOOST_CHECK( !garbage.error.IsEmpty() );
}


BOOST_AUTO_TEST_SUITE_END()
