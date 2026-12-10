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
 * kicad-custom SI reflection analysis: setups saved in the project file ("kicad_custom_si").
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <pcbnew_utils/board_file_utils.h>

#include <filesystem>
#include <fstream>

#include <json_common.h>
#include <project.h>
#include <project/project_file.h>
#include <settings/settings_manager.h>

#include <si/si_setup.h>

namespace fs = std::filesystem;


namespace
{

SI_SETUP fullSetup()
{
    SI_SETUP s;
    s.net = wxS( "DP_P" );
    s.diffPair = true;
    s.rising = false;
    s.vHigh = 1.8;
    s.tr = 150e-12;
    s.copperLoss = false;
    s.seriesValues[wxS( "R3" )] = 22.0;
    s.seriesValues[wxS( "C1" )] = 1e-7;

    SI_ENDPOINT drv;
    drv.pad = wxS( "U2-1" );
    drv.role = SI_ROLE::DRIVER;
    drv.kind = SI_MODEL_KIND::IBIS;
    drv.rs = 33.0;
    drv.ibis = { wxS( "${KIPRJMOD}/models/part.ibs" ), wxS( "Virtual" ), wxS( "Output" ), wxS( "max" ) };

    SI_ENDPOINT rx;
    rx.pad = wxS( "R18-1" );
    rx.role = SI_ROLE::RECEIVER;
    rx.cIn = 3e-12;
    rx.rTerm = 50.0;
    rx.vTerm = 0.9;
    rx.rDiff = 100.0;

    SI_ENDPOINT off;
    off.pad = wxS( "R19-1" );
    off.role = SI_ROLE::OFF;

    s.endpoints = { drv, rx, off };
    return s;
}


void checkEqual( const SI_SETUP& a, const SI_SETUP& b )
{
    BOOST_CHECK( a.net == b.net );
    BOOST_CHECK_EQUAL( a.diffPair, b.diffPair );
    BOOST_CHECK_EQUAL( a.rising, b.rising );
    BOOST_CHECK_EQUAL( a.vHigh, b.vHigh );
    BOOST_CHECK_EQUAL( a.tr, b.tr );
    BOOST_CHECK_EQUAL( a.copperLoss, b.copperLoss );
    BOOST_CHECK( a.seriesValues == b.seriesValues );
    BOOST_REQUIRE_EQUAL( a.endpoints.size(), b.endpoints.size() );

    for( size_t i = 0; i < a.endpoints.size(); ++i )
    {
        const SI_ENDPOINT& x = a.endpoints[i];
        const SI_ENDPOINT& y = b.endpoints[i];

        BOOST_CHECK( x.pad == y.pad );
        BOOST_CHECK( x.role == y.role );
        BOOST_CHECK( x.kind == y.kind );
        BOOST_CHECK_EQUAL( x.rs, y.rs );
        BOOST_CHECK_EQUAL( x.cIn, y.cIn );
        BOOST_CHECK( x.rTerm == y.rTerm );
        BOOST_CHECK_EQUAL( x.vTerm, y.vTerm );
        BOOST_CHECK( x.rDiff == y.rDiff );
        BOOST_CHECK( x.ibis.file == y.ibis.file );
        BOOST_CHECK( x.ibis.component == y.ibis.component );
        BOOST_CHECK( x.ibis.model == y.ibis.model );
        BOOST_CHECK( x.ibis.corner == y.ibis.corner );
    }
}


/// A copy of the si_topology project in a fresh temp folder
fs::path copyProject( const std::string& aName )
{
    fs::path dir = fs::temp_directory_path() / "kicad_si_settings_test" / aName;
    fs::remove_all( dir );
    fs::create_directories( dir );

    fs::path pro = dir / "si_topology.kicad_pro";
    fs::copy_file( fs::path( KI_TEST::GetPcbnewTestDataDir() ) / "si" / "si_topology.kicad_pro", pro );
    return pro;
}


nlohmann::json readJson( const fs::path& aPath )
{
    std::ifstream in( aPath );
    return nlohmann::json::parse( in );
}

} // namespace


BOOST_AUTO_TEST_SUITE( SiSettings )


BOOST_AUTO_TEST_CASE( SetupJsonRoundTrip )
{
    nlohmann::json js = SiSetupsToJson( { fullSetup() } );

    BOOST_CHECK_EQUAL( js.at( "version" ).get<int>(), 1 );
    BOOST_CHECK( js.at( "setups" )[0].at( "endpoints" )[2].at( "r_term" ).is_null() );

    wxString              warning;
    std::vector<SI_SETUP> back = SiSetupsFromJson( js, &warning );

    BOOST_CHECK( warning.IsEmpty() );
    BOOST_REQUIRE_EQUAL( back.size(), 1u );
    checkEqual( back[0], fullSetup() );
}


BOOST_AUTO_TEST_CASE( NewerVersionIgnored )
{
    nlohmann::json js = SiSetupsToJson( { fullSetup() } );
    js["version"] = 2;

    wxString warning;
    BOOST_CHECK( SiSetupsFromJson( js, &warning ).empty() );
    BOOST_CHECK( !warning.IsEmpty() );

    BOOST_CHECK( SiSetupsFromJson( nlohmann::json(), &warning ).empty() );
    BOOST_CHECK( SiSetupsFromJson( nlohmann::json( "garbage" ), &warning ).empty() );
}


BOOST_AUTO_TEST_CASE( AbsentWhenUnused )
{
    fs::path pro = copyProject( "absent" );

    {
        SETTINGS_MANAGER mgr;
        BOOST_REQUIRE( mgr.LoadProject( wxString( pro.string() ) ) );
        BOOST_CHECK( mgr.Prj().GetProjectFile().m_SiSetups.empty() );
        BOOST_REQUIRE( mgr.SaveProject() );
    }

    BOOST_CHECK( !readJson( pro ).contains( "kicad_custom_si" ) );
}


BOOST_AUTO_TEST_CASE( RoundTripThroughProjectFile )
{
    fs::path pro = copyProject( "roundtrip" );

    {
        SETTINGS_MANAGER mgr;
        BOOST_REQUIRE( mgr.LoadProject( wxString( pro.string() ) ) );
        mgr.Prj().GetProjectFile().m_SiSetups = SiSetupsToJson( { fullSetup() } ).dump();
        BOOST_REQUIRE( mgr.SaveProject() );
    }

    BOOST_CHECK( readJson( pro ).contains( "kicad_custom_si" ) );

    SETTINGS_MANAGER mgr;
    BOOST_REQUIRE( mgr.LoadProject( wxString( pro.string() ) ) );

    wxString              warning;
    std::vector<SI_SETUP> back =
            SiSetupsFromJson( nlohmann::json::parse( mgr.Prj().GetProjectFile().m_SiSetups ), &warning );

    BOOST_REQUIRE_EQUAL( back.size(), 1u );
    checkEqual( back[0], fullSetup() );
}


BOOST_AUTO_TEST_CASE( NewerSectionPreservedOnSave )
{
    fs::path       pro = copyProject( "newer" );
    nlohmann::json js = readJson( pro );
    js["kicad_custom_si"] = { { "version", 7 }, { "future", { 1, 2, 3 } } };
    std::ofstream( pro ) << js.dump( 2 );

    {
        SETTINGS_MANAGER mgr;
        BOOST_REQUIRE( mgr.LoadProject( wxString( pro.string() ) ) );
        BOOST_REQUIRE( mgr.SaveProject() );
    }

    BOOST_CHECK( readJson( pro ).at( "kicad_custom_si" ) == js.at( "kicad_custom_si" ) );
}


BOOST_AUTO_TEST_SUITE_END()
