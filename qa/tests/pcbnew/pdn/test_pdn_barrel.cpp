/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/**
 * @file test_pdn_barrel.cpp
 * kicad-custom PDN IR drop: copper spans from the stackup and via / PTH barrel resistances.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <base_units.h>
#include <board.h>
#include <board_design_settings.h>
#include <footprint.h>
#include <pad.h>
#include <pcb_track.h>

#include <pdn/pdn_board_model.h>

#include "pdn_test_utils.h"


namespace
{

constexpr double TOL = 1e-6;            // relative
constexpr double PLATING = 0.020;       // mm

PCB_VIA* addVia( BOARD& aBoard, VIATYPE aType = VIATYPE::THROUGH, PCB_LAYER_ID aTop = F_Cu,
                 PCB_LAYER_ID aBottom = B_Cu )
{
    PCB_VIA* via = new PCB_VIA( &aBoard );
    via->SetPosition( VECTOR2I( 0, 0 ) );
    via->SetViaType( aType );
    via->SetLayerPair( aTop, aBottom );
    via->SetDrill( pcbIUScale.mmToIU( 0.3 ) );
    via->SetWidth( PADSTACK::ALL_LAYERS, pcbIUScale.mmToIU( 0.6 ) );
    aBoard.Add( via );
    return via;
}


LSET allCopper( const BOARD& aBoard )
{
    return LSET::AllCuMask( aBoard.GetCopperLayerCount() );
}


void checkSegment( const PDN_BARREL_SEGMENT& aSeg, PCB_LAYER_ID aTop, PCB_LAYER_ID aBottom, double aMilliOhm )
{
    BOOST_CHECK_EQUAL( aSeg.m_Top, aTop );
    BOOST_CHECK_EQUAL( aSeg.m_Bottom, aBottom );
    BOOST_CHECK_CLOSE_FRACTION( aSeg.m_ResistanceOhm * 1e3, aMilliOhm, TOL );
}

} // namespace


BOOST_AUTO_TEST_SUITE( PdnBarrel )


BOOST_AUTO_TEST_CASE( CopperSpan )
{
    BOARD board2;
    PDN_TEST::SetStackup( board2, PDN_TEST::STACKUP::S2 );
    const BOARD_STACKUP& s2 = board2.GetDesignSettings().GetStackupDescriptor();
    BOOST_CHECK_CLOSE_FRACTION( PdnCopperSpanMm( s2, F_Cu, B_Cu ), 1.565, TOL );
    BOOST_CHECK_CLOSE_FRACTION( PdnCopperSpanMm( s2, B_Cu, F_Cu ), 1.565, TOL );

    BOARD board4;
    PDN_TEST::SetStackup( board4, PDN_TEST::STACKUP::S4 );
    const BOARD_STACKUP& s4 = board4.GetDesignSettings().GetStackupDescriptor();
    BOOST_CHECK_CLOSE_FRACTION( PdnCopperSpanMm( s4, F_Cu, In1_Cu ), 0.235, TOL );
    BOOST_CHECK_CLOSE_FRACTION( PdnCopperSpanMm( s4, In1_Cu, In2_Cu ), 1.035, TOL );
    BOOST_CHECK_CLOSE_FRACTION( PdnCopperSpanMm( s4, F_Cu, B_Cu ), 1.505, TOL );
    BOOST_CHECK_EQUAL( PdnCopperSpanMm( s4, In1_Cu, In1_Cu ), 0.0 );
}


BOOST_AUTO_TEST_CASE( ThroughViaTwoLayer )
{
    BOARD board;
    PDN_TEST::SetStackup( board, PDN_TEST::STACKUP::S2 );
    PCB_VIA* via = addVia( board );

    std::vector<PDN_BARREL_SEGMENT> segs = PdnBarrelSegments( *via, board.GetDesignSettings().GetStackupDescriptor(),
                                                              allCopper( board ), PDN_TEST::RHO, PLATING );
    BOOST_REQUIRE_EQUAL( segs.size(), 1u );
    checkSegment( segs[0], F_Cu, B_Cu, 1.338791 );
    BOOST_CHECK_CLOSE_FRACTION( segs[0].m_SpanMm, 1.565, TOL );
}


BOOST_AUTO_TEST_CASE( ThroughViaFourLayerAllLanded )
{
    BOARD board;
    PDN_TEST::SetStackup( board, PDN_TEST::STACKUP::S4 );
    PCB_VIA* via = addVia( board );

    std::vector<PDN_BARREL_SEGMENT> segs = PdnBarrelSegments( *via, board.GetDesignSettings().GetStackupDescriptor(),
                                                              allCopper( board ), PDN_TEST::RHO, PLATING );
    BOOST_REQUIRE_EQUAL( segs.size(), 3u );
    checkSegment( segs[0], F_Cu, In1_Cu, 0.2010326 );
    checkSegment( segs[1], In1_Cu, In2_Cu, 0.8853988 );
    checkSegment( segs[2], In2_Cu, B_Cu, 0.2010326 );
}


BOOST_AUTO_TEST_CASE( ThroughViaSkipsUnlandedLayers )
{
    BOARD board;
    PDN_TEST::SetStackup( board, PDN_TEST::STACKUP::S4 );
    PCB_VIA* via = addVia( board );

    std::vector<PDN_BARREL_SEGMENT> segs = PdnBarrelSegments( *via, board.GetDesignSettings().GetStackupDescriptor(),
                                                              LSET( { F_Cu, B_Cu } ), PDN_TEST::RHO, PLATING );
    BOOST_REQUIRE_EQUAL( segs.size(), 1u );
    checkSegment( segs[0], F_Cu, B_Cu, 1.287464 );
}


BOOST_AUTO_TEST_CASE( BlindVia )
{
    BOARD board;
    PDN_TEST::SetStackup( board, PDN_TEST::STACKUP::S4 );
    PCB_VIA* via = addVia( board, VIATYPE::BLIND, F_Cu, In1_Cu );

    std::vector<PDN_BARREL_SEGMENT> segs = PdnBarrelSegments( *via, board.GetDesignSettings().GetStackupDescriptor(),
                                                              allCopper( board ), PDN_TEST::RHO, PLATING );
    BOOST_REQUIRE_EQUAL( segs.size(), 1u );
    checkSegment( segs[0], F_Cu, In1_Cu, 0.2010326 );
}


BOOST_AUTO_TEST_CASE( BackdrilledStubDropped )
{
    BOARD board;
    PDN_TEST::SetStackup( board, PDN_TEST::STACKUP::S4 );
    PCB_VIA* via = addVia( board );
    via->SetTertiaryDrillSize( std::optional<int>( pcbIUScale.mmToIU( 0.5 ) ) );
    via->SetTertiaryDrillStartLayer( B_Cu );
    via->SetTertiaryDrillEndLayer( B_Cu );

    BOOST_REQUIRE( via->IsBackdrilledOrPostMachined( B_Cu ) );

    std::vector<PDN_BARREL_SEGMENT> segs = PdnBarrelSegments( *via, board.GetDesignSettings().GetStackupDescriptor(),
                                                              allCopper( board ), PDN_TEST::RHO, PLATING );
    BOOST_REQUIRE_EQUAL( segs.size(), 2u );
    checkSegment( segs[0], F_Cu, In1_Cu, 0.2010326 );
    checkSegment( segs[1], In1_Cu, In2_Cu, 0.8853988 );
}


BOOST_AUTO_TEST_CASE( PthPadBarrel )
{
    BOARD board;
    PDN_TEST::SetStackup( board, PDN_TEST::STACKUP::S2 );

    FOOTPRINT* fp = new FOOTPRINT( &board );
    board.Add( fp );

    PAD* pad = new PAD( fp );
    pad->SetAttribute( PAD_ATTRIB::PTH );
    pad->SetLayerSet( PAD::PTHMask() );
    pad->SetShape( PADSTACK::ALL_LAYERS, PAD_SHAPE::CIRCLE );
    pad->SetSize( PADSTACK::ALL_LAYERS, VECTOR2I( pcbIUScale.mmToIU( 1.8 ), pcbIUScale.mmToIU( 1.8 ) ) );
    pad->SetDrillShape( PAD_DRILL_SHAPE::CIRCLE );
    pad->SetDrillSize( VECTOR2I( pcbIUScale.mmToIU( 1.0 ), pcbIUScale.mmToIU( 1.0 ) ) );
    pad->SetNumber( wxS( "1" ) );
    fp->Add( pad );

    std::vector<PDN_BARREL_SEGMENT> segs = PdnBarrelSegments( *pad, board.GetDesignSettings().GetStackupDescriptor(),
                                                              allCopper( board ), PDN_TEST::RHO, PLATING );
    BOOST_REQUIRE_EQUAL( segs.size(), 1u );
    checkSegment( segs[0], F_Cu, B_Cu, 0.4200130 );
}


BOOST_AUTO_TEST_SUITE_END()
