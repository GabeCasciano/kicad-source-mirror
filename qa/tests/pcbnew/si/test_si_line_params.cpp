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
 * kicad-custom SI reflection analysis: line parameters from feature 2's impedance calculator.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <pcbnew_utils/board_test_utils.h>

#include <cmath>

#include <board.h>
#include <board_design_settings.h>
#include <board_stackup_manager/board_stackup.h>
#include <impedance/board_impedance.h>
#include <settings/settings_manager.h>

#include <si/si_line_params.h>
#include <si/si_models.h>


namespace
{

struct SI_LINE_PARAMS_FIXTURE
{
    SI_LINE_PARAMS_FIXTURE()
    {
        KI_TEST::LoadBoard( m_settingsManager, wxS( "impedance/jlc04161h_7628" ), m_board );
    }

    /// nm: feature 2's width for aTarget ohms on F.Cu (single, or a pair at aGap)
    int Width( double aTarget, std::optional<int> aGap = {} )
    {
        BOARD_IMPEDANCE    imp( *m_board );
        std::optional<int> w = imp.SolveWidth( F_Cu, aGap, imp.GetReferenceLayers( F_Cu ), aTarget );
        BOOST_REQUIRE( w );
        return *w;
    }

    SETTINGS_MANAGER       m_settingsManager;
    std::unique_ptr<BOARD> m_board;
};

} // namespace


BOOST_FIXTURE_TEST_SUITE( SiLineParams, SI_LINE_PARAMS_FIXTURE )


BOOST_AUTO_TEST_CASE( StackupParamsConsistent )
{
    SI_STACKUP_LINE_PARAMS       params( *m_board, false );
    wxString                     error;
    std::optional<SI_LINE_MODEL> line = params.Single( F_Cu, Width( 50.0 ), &error );

    BOOST_REQUIRE_MESSAGE( line, error );
    BOOST_CHECK_CLOSE( line->z0, 50.0, 2.0 );

    SI_RLGC rlgc = SiRlgc( *line );
    BOOST_CHECK_CLOSE( std::sqrt( rlgc.l / rlgc.c ), line->z0, 1e-4 );
    BOOST_CHECK_CLOSE( std::sqrt( rlgc.l * rlgc.c ), line->tdPerM, 1e-4 );

    // 4-layer FR-4 microstrip: 5–7 ns/m
    BOOST_CHECK_GT( line->tdPerM, 5e-9 );
    BOOST_CHECK_LT( line->tdPerM, 7e-9 );
}


BOOST_AUTO_TEST_CASE( CopperLossToggle )
{
    const int width = Width( 50.0 );

    std::optional<SI_LINE_MODEL> lossless = SI_STACKUP_LINE_PARAMS( *m_board, false ).Single( F_Cu, width, nullptr );
    std::optional<SI_LINE_MODEL> lossy = SI_STACKUP_LINE_PARAMS( *m_board, true ).Single( F_Cu, width, nullptr );

    BOOST_REQUIRE( lossless && lossy );
    BOOST_CHECK_EQUAL( lossless->rPerM, 0.0 );

    // F.Cu is 40.64 µm in this stackup
    BOOST_CHECK_SMALL( lossy->rPerM - SiCopperRPerM( width * 1e-9, 40.64e-6 ), 1e-9 );
    BOOST_CHECK_EQUAL( lossy->z0, lossless->z0 );
}


BOOST_AUTO_TEST_CASE( CoupledEvenAboveOdd )
{
    const int gap = 200000;
    const int width = Width( 90.0, gap );

    SI_STACKUP_LINE_PARAMS       params( *m_board, false );
    wxString                     error;
    std::optional<SI_PAIR_MODEL> pair = params.Coupled( F_Cu, width, gap, &error );

    BOOST_REQUIRE_MESSAGE( pair, error );
    BOOST_CHECK_GT( pair->even.z0, pair->odd.z0 );
    BOOST_CHECK_GT( pair->odd.z0, 0.0 );
    BOOST_CHECK_SMALL( 2 * pair->odd.z0 - 90.0, 2.0 );
    BOOST_CHECK_GE( pair->even.tdPerM, pair->odd.tdPerM );
}


BOOST_AUTO_TEST_CASE( ReportsUnanalysableLayer )
{
    // Files can't hold fewer than two copper layers: a stackup with F.Cu alone, as feature 2's
    // InvalidNamesLayerAndWidth builds it
    BOARD          board;
    BOARD_STACKUP& stackup = board.GetDesignSettings().GetStackupDescriptor();
    stackup.RemoveAll();

    BOARD_STACKUP_ITEM* copper = new BOARD_STACKUP_ITEM( BS_ITEM_TYPE_COPPER );
    copper->SetBrdLayerId( F_Cu );
    stackup.Add( copper );

    BOARD_STACKUP_ITEM* core = new BOARD_STACKUP_ITEM( BS_ITEM_TYPE_DIELECTRIC );
    core->SetThickness( 1500000 );
    stackup.Add( core );
    board.GetDesignSettings().m_HasStackup = true;

    SI_STACKUP_LINE_PARAMS params( board, true );
    wxString               error;

    BOOST_CHECK( !params.Single( F_Cu, 200000, &error ) );
    BOOST_CHECK_MESSAGE( error.Contains( wxS( "F.Cu" ) ), error );
    BOOST_CHECK_MESSAGE( error.Contains( wxS( "0.2" ) ), error );
}


BOOST_AUTO_TEST_CASE( FixedParamsExactKeys )
{
    SI_FIXED_LINE_PARAMS params;
    params.Set( F_Cu, 200000, { 50.0, 6e-9, 0.0 } );
    params.SetPair( F_Cu, 200000, 150000, { { 60.0, 6.5e-9, 0.0 }, { 45.0, 6e-9, 0.0 } } );

    wxString error;
    BOOST_REQUIRE( params.Single( F_Cu, 200000, &error ) );
    BOOST_CHECK_EQUAL( params.Single( F_Cu, 200000, &error )->z0, 50.0 );
    BOOST_CHECK( !params.Single( F_Cu, 200001, &error ) );
    BOOST_CHECK( error.Contains( wxS( "F.Cu" ) ) );
    BOOST_REQUIRE( params.Coupled( F_Cu, 200000, 150000, &error ) );
    BOOST_CHECK_EQUAL( params.Coupled( F_Cu, 200000, 150000, &error )->odd.z0, 45.0 );
    BOOST_CHECK( !params.Coupled( In1_Cu, 200000, 150000, &error ) );
}


BOOST_AUTO_TEST_SUITE_END()
