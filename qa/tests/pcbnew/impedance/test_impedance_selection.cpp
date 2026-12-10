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
 * @file test_impedance_selection.cpp
 * kicad-custom impedance profiles: grouping the selected tracks for the panel's tolerance bars.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <pcbnew_utils/board_test_utils.h>

#include <board.h>
#include <impedance/board_impedance.h>
#include <impedance/impedance_selection.h>
#include <pcb_track.h>
#include <project.h>
#include <project/project_file.h>
#include <settings/settings_manager.h>


struct IMPEDANCE_SELECTION_FIXTURE
{
    IMPEDANCE_SELECTION_FIXTURE()
    {
        KI_TEST::LoadBoard( m_settingsManager, wxS( "impedance/jlc06161h_3313" ), m_board );
    }

    const PCB_TRACK* track( const wxString& aNet, PCB_LAYER_ID aLayer, double aX1, double aY1, double aX2,
                            double aY2 )
    {
        const VECTOR2I start( pcbIUScale.mmToIU( aX1 ), pcbIUScale.mmToIU( aY1 ) );
        const VECTOR2I end( pcbIUScale.mmToIU( aX2 ), pcbIUScale.mmToIU( aY2 ) );

        for( PCB_TRACK* t : m_board->Tracks() )
        {
            if( t->GetNetname() == aNet && t->GetLayer() == aLayer && t->GetStart() == start && t->GetEnd() == end )
                return t;
        }

        return nullptr;
    }

    const PCB_TRACK* sig50() { return track( wxS( "SIG50" ), F_Cu, 20, 20, 40, 20 ); }
    const PCB_TRACK* dp() { return track( wxS( "USB_D+" ), F_Cu, 10, 10, 30, 10 ); }
    const PCB_TRACK* dn() { return track( wxS( "USB_D-" ), F_Cu, 10, 10.288, 30, 10.288 ); }
    const PCB_TRACK* stub() { return track( wxS( "USB_D+" ), F_Cu, 30, 10, 35, 15 ); }
    const PCB_TRACK* n1() { return track( wxS( "N1" ), B_Cu, 10, 35, 30, 35 ); }

    SETTINGS_MANAGER       m_settingsManager;
    std::unique_ptr<BOARD> m_board;
};


BOOST_FIXTURE_TEST_SUITE( ImpedanceSelection, IMPEDANCE_SELECTION_FIXTURE )


BOOST_AUTO_TEST_CASE( GroupsPairAndSingles )
{
    BOOST_REQUIRE( sig50() && dp() && dn() && stub() );

    const BOARD_IMPEDANCE                        imp( *m_board );
    const std::vector<IMPEDANCE_SELECTION_GROUP> groups =
            GroupSelectedTracks( imp, { stub(), dn(), sig50(), dp() } );

    BOOST_REQUIRE_EQUAL( groups.size(), 3 );

    const IMPEDANCE_SELECTION_GROUP& single = groups[0];
    BOOST_CHECK_EQUAL( single.Nets, wxString( wxS( "SIG50" ) ) );
    BOOST_CHECK_EQUAL( single.Profile, wxString( wxS( "SE50" ) ) );
    BOOST_CHECK_CLOSE( single.Target, 50.0, 1e-9 );
    BOOST_CHECK( !single.Differential );
    BOOST_CHECK( !single.Uncoupled );
    BOOST_CHECK_EQUAL( single.Width, 150876 );
    BOOST_CHECK_EQUAL( single.TrackCount, 1 );
    BOOST_CHECK( single.Layer == F_Cu );
    BOOST_CHECK( !single.Gap.has_value() );
    BOOST_CHECK_EQUAL( single.Key.Width, 150876 );
    BOOST_CHECK( single.Key.BottomRef == In1_Cu );

    const IMPEDANCE_SELECTION_GROUP& stubGroup = groups[1];
    BOOST_CHECK_EQUAL( stubGroup.Nets, wxString( wxS( "USB_D+" ) ) );
    BOOST_CHECK( stubGroup.Differential );
    BOOST_CHECK( stubGroup.Uncoupled );
    BOOST_CHECK( !stubGroup.Gap.has_value() );
    BOOST_CHECK_EQUAL( stubGroup.TrackCount, 1 );

    const IMPEDANCE_SELECTION_GROUP& pair = groups[2];
    BOOST_CHECK_EQUAL( pair.Nets, wxString( wxS( "USB_D+ / USB_D-" ) ) );
    BOOST_CHECK_EQUAL( pair.TrackCount, 2 );
    BOOST_REQUIRE( pair.Gap.has_value() );
    BOOST_CHECK_LE( std::abs( *pair.Gap - 152400 ), 1000 );
    BOOST_CHECK_EQUAL( pair.Profile, wxString( wxS( "USB90" ) ) );
    BOOST_CHECK_CLOSE( pair.Target, 90.0, 1e-9 );
    BOOST_CHECK( pair.Differential );
    BOOST_CHECK( !pair.Uncoupled );
    BOOST_CHECK_EQUAL( pair.Key.Gap, *pair.Gap );
}


BOOST_AUTO_TEST_CASE( NoProfileListed )
{
    BOOST_REQUIRE( n1() );

    const BOARD_IMPEDANCE                        imp( *m_board );
    const std::vector<IMPEDANCE_SELECTION_GROUP> groups = GroupSelectedTracks( imp, { n1() } );

    BOOST_REQUIRE_EQUAL( groups.size(), 1 );
    BOOST_CHECK( groups[0].Profile.IsEmpty() );
    BOOST_CHECK_EQUAL( groups[0].Nets, wxString( wxS( "N1" ) ) );
    BOOST_CHECK( groups[0].Layer == B_Cu );
}


BOOST_AUTO_TEST_CASE( ToleranceFromData )
{
    m_board->GetProject()->GetProjectFile().m_ImpedanceData.Ensure( wxS( "SE50" ), true ).TolerancePct = 5.0;

    const BOARD_IMPEDANCE                        imp( *m_board );
    const std::vector<IMPEDANCE_SELECTION_GROUP> groups = GroupSelectedTracks( imp, { sig50(), dp(), dn() } );

    BOOST_REQUIRE_EQUAL( groups.size(), 2 );
    BOOST_CHECK_CLOSE( groups[0].TolerancePct, 5.0, 1e-9 );     // SE50, managed
    BOOST_CHECK_CLOSE( groups[1].TolerancePct, 10.0, 1e-9 );    // USB90, unmanaged
}


BOOST_AUTO_TEST_CASE( EmptySelection )
{
    const BOARD_IMPEDANCE imp( *m_board );
    BOOST_CHECK( GroupSelectedTracks( imp, {} ).empty() );
    BOOST_CHECK( GroupSelectedTracks( imp, { nullptr } ).empty() );
}


BOOST_AUTO_TEST_SUITE_END()
