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
 * @file test_pdn_extract.cpp
 * kicad-custom PDN IR drop: the net's copper, port anchors, via landings and barrels taken
 * from a board.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <base_units.h>
#include <board.h>
#include <footprint.h>
#include <netinfo.h>
#include <pad.h>
#include <pcb_shape.h>
#include <pcb_track.h>
#include <zone.h>
#include <pcbnew_utils/board_test_utils.h>

#include <pdn/pdn_board_model.h>

#include "pdn_test_utils.h"


namespace
{

constexpr double RHO = 1.72e-8;
constexpr double PLATING = 0.020;   // mm
constexpr double MM2 = 1e12;        // IU^2 per mm^2


int netCode( const BOARD& aBoard, const wxString& aName )
{
    const NETINFO_ITEM* net = aBoard.FindNet( aName );
    BOOST_REQUIRE( net );
    return net->GetNetCode();
}


const PDN_LAYER_GEOMETRY* layerOf( const PDN_EXTRACTED& aExtracted, PCB_LAYER_ID aLayer )
{
    for( const PDN_LAYER_GEOMETRY& layer : aExtracted.m_Layers )
    {
        if( layer.m_Layer == aLayer )
            return &layer;
    }

    return nullptr;
}


double areaMm2( SHAPE_POLY_SET aPoly )
{
    return aPoly.Area() / MM2;
}


double copperAreaMm2( const PDN_EXTRACTED& aExtracted, PCB_LAYER_ID aLayer )
{
    const PDN_LAYER_GEOMETRY* layer = layerOf( aExtracted, aLayer );
    return layer ? areaMm2( layer->m_Copper ) : 0.0;
}


/// The layer and the anchor with id aId
std::pair<PCB_LAYER_ID, const PDN_ANCHOR*> findAnchor( const PDN_EXTRACTED& aExtracted, int aId )
{
    for( const PDN_LAYER_GEOMETRY& layer : aExtracted.m_Layers )
    {
        for( const PDN_ANCHOR& anchor : layer.m_Anchors )
        {
            if( anchor.m_Id == aId )
                return { layer.m_Layer, &anchor };
        }
    }

    return { UNDEFINED_LAYER, nullptr };
}


PDN_EXTRACTED extractPlus( const BOARD& aBoard, const std::set<KIID>& aPorts = {} )
{
    return PdnExtractNet( aBoard, netCode( aBoard, wxS( "+3V3" ) ), aPorts, RHO, PLATING );
}


std::set<KIID> stripPorts( const BOARD& aBoard )
{
    PAD* u1 = PDN_TEST::FindPad( aBoard, wxS( "U1" ), wxS( "1" ) );
    PAD* u2 = PDN_TEST::FindPad( aBoard, wxS( "U2" ), wxS( "1" ) );
    BOOST_REQUIRE( u1 && u2 );
    return { u1->m_Uuid, u2->m_Uuid };
}

} // namespace


BOOST_AUTO_TEST_SUITE( PdnExtract )


BOOST_AUTO_TEST_CASE( StripCopperArea )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    PDN_EXTRACTED          ex = extractPlus( *board );

    const PDN_LAYER_GEOMETRY* front = layerOf( ex, F_Cu );
    BOOST_REQUIRE( front );
    BOOST_CHECK_EQUAL( front->m_Copper.OutlineCount(), 1 );
    BOOST_CHECK_CLOSE( copperAreaMm2( ex, F_Cu ), 520.0, 0.5 );
    BOOST_CHECK_SMALL( copperAreaMm2( ex, B_Cu ), 1e-9 );
    BOOST_CHECK( ex.m_StaleZones.empty() );
}


BOOST_AUTO_TEST_CASE( PortPadsBecomeAnchors )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    const std::set<KIID>   ports = stripPorts( *board );
    PDN_EXTRACTED          ex = extractPlus( *board, ports );

    BOOST_REQUIRE_EQUAL( ex.m_PortPads.size(), 2u );
    std::set<int> ids;

    for( const KIID& port : ports )
    {
        BOOST_REQUIRE( ex.m_PortPads.count( port ) );
        const PDN_TERMINAL& terminal = ex.m_PortPads.at( port );
        BOOST_CHECK_EQUAL( terminal.m_Pad, wxS( "1" ) );
        BOOST_REQUIRE_EQUAL( terminal.m_Anchors.size(), 1u );

        auto [layer, anchor] = findAnchor( ex, terminal.m_Anchors[0] );
        BOOST_REQUIRE( anchor );
        BOOST_CHECK_EQUAL( layer, F_Cu );
        BOOST_CHECK_CLOSE( areaMm2( anchor->m_Shape ), 10.0, 1.0 );
        ids.insert( anchor->m_Id );
    }

    BOOST_CHECK_EQUAL( ids.size(), 2u );
}


BOOST_AUTO_TEST_CASE( RotatedPadAnchorArea )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    PAD*                   u2 = PDN_TEST::FindPad( *board, wxS( "U2" ), wxS( "1" ) );
    BOOST_REQUIRE( u2 );
    u2->GetParentFootprint()->SetOrientation( EDA_ANGLE( 30.0, DEGREES_T ) );

    PDN_EXTRACTED ex = extractPlus( *board, { u2->m_Uuid } );

    BOOST_REQUIRE( ex.m_PortPads.count( u2->m_Uuid ) );
    const PDN_TERMINAL& terminal = ex.m_PortPads.at( u2->m_Uuid );
    BOOST_REQUIRE_EQUAL( terminal.m_Anchors.size(), 1u );

    auto [layer, anchor] = findAnchor( ex, terminal.m_Anchors[0] );
    BOOST_REQUIRE( anchor );
    BOOST_CHECK_CLOSE( areaMm2( anchor->m_Shape ), 10.0, 0.5 );
}


BOOST_AUTO_TEST_CASE( CurvedPortPadAnchorInsideCopper )
{
    // A free (thermal-relieved) round pad edge is the copper boundary. The anchor must follow
    // the same polygon, or it bulges out of the copper between the copper's chord vertices.
    for( PAD_SHAPE shape : { PAD_SHAPE::CIRCLE, PAD_SHAPE::ROUNDRECT } )
    {
        std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard( ZONE_CONNECTION::THERMAL );
        PAD* pad = PDN_TEST::AddSmdPad( *board, wxS( "U3" ), VECTOR2D( 26, 5 ), VECTOR2D( 3, 3 ), F_Cu,
                                        netCode( *board, wxS( "+3V3" ) ) );
        pad->SetShape( PADSTACK::ALL_LAYERS, shape );

        if( shape == PAD_SHAPE::ROUNDRECT )
            pad->SetRoundRectRadiusRatio( PADSTACK::ALL_LAYERS, 0.25 );

        board->BuildConnectivity();
        KI_TEST::FillZones( board.get() );

        PDN_EXTRACTED ex = extractPlus( *board, { pad->m_Uuid } );
        BOOST_REQUIRE( ex.m_PortPads.count( pad->m_Uuid ) );
        const PDN_TERMINAL& terminal = ex.m_PortPads.at( pad->m_Uuid );
        BOOST_REQUIRE_EQUAL( terminal.m_Anchors.size(), 1u );

        auto [layer, anchor] = findAnchor( ex, terminal.m_Anchors[0] );
        BOOST_REQUIRE( anchor );
        const PDN_LAYER_GEOMETRY* front = layerOf( ex, F_Cu );
        BOOST_REQUIRE( front );

        SHAPE_POLY_SET outside = anchor->m_Shape;
        outside.BooleanSubtract( front->m_Copper );
        BOOST_TEST_MESSAGE( "shape " << int( shape ) << ": anchor area outside copper " << areaMm2( outside )
                                     << " mm2" );
        BOOST_CHECK_SMALL( areaMm2( outside ), 1e-5 );
    }
}


BOOST_AUTO_TEST_CASE( OtherNetExcluded )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();

    NETINFO_ITEM* gnd = new NETINFO_ITEM( board.get(), wxS( "GND" ) );
    board->Add( gnd );
    PDN_TEST::AddZone( *board, B_Cu, gnd->GetNetCode(), 0, 0, 52, 10 );
    board->BuildConnectivity();
    KI_TEST::FillZones( board.get() );

    PDN_EXTRACTED ex = extractPlus( *board );

    BOOST_CHECK_SMALL( copperAreaMm2( ex, B_Cu ), 1e-9 );
    BOOST_CHECK_CLOSE( copperAreaMm2( ex, F_Cu ), 520.0, 0.5 );
}


BOOST_AUTO_TEST_CASE( StaleZoneReported )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    BOOST_REQUIRE_EQUAL( board->Zones().size(), 1u );
    ZONE* zone = board->Zones().front();
    zone->SetNeedRefill( true );

    PDN_EXTRACTED ex = extractPlus( *board );

    BOOST_REQUIRE_EQUAL( ex.m_StaleZones.size(), 1u );
    BOOST_CHECK( ex.m_StaleZones.front() == zone->m_Uuid );
}


BOOST_AUTO_TEST_CASE( ThermalReliefKeepsSpokes )
{
    std::unique_ptr<BOARD> full = PDN_TEST::MakeStripBoard( ZONE_CONNECTION::FULL );
    std::unique_ptr<BOARD> thermal = PDN_TEST::MakeStripBoard( ZONE_CONNECTION::THERMAL );

    PDN_EXTRACTED fullEx = extractPlus( *full );
    PDN_EXTRACTED thermalEx = extractPlus( *thermal );

    const PDN_LAYER_GEOMETRY* front = layerOf( thermalEx, F_Cu );
    BOOST_REQUIRE( front );
    BOOST_CHECK_EQUAL( front->m_Copper.OutlineCount(), 1 );
    BOOST_CHECK_LT( copperAreaMm2( thermalEx, F_Cu ), copperAreaMm2( fullEx, F_Cu ) );
    BOOST_TEST_MESSAGE( "thermal " << copperAreaMm2( thermalEx, F_Cu ) << " mm2, full "
                                   << copperAreaMm2( fullEx, F_Cu ) << " mm2" );
}


BOOST_AUTO_TEST_CASE( NetCopperShapeIncluded )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();

    // 5 x 5 mm, straddling the strip's top edge (y = 10) by 2.5 mm
    PCB_SHAPE* shape = new PCB_SHAPE( board.get(), SHAPE_T::RECTANGLE );
    shape->SetStart( VECTOR2I( pcbIUScale.mmToIU( 23.5 ), pcbIUScale.mmToIU( 7.5 ) ) );
    shape->SetEnd( VECTOR2I( pcbIUScale.mmToIU( 28.5 ), pcbIUScale.mmToIU( 12.5 ) ) );
    shape->SetStroke( STROKE_PARAMS( 0 ) );
    shape->SetFilled( true );
    shape->SetLayer( F_Cu );
    shape->SetNetCode( netCode( *board, wxS( "+3V3" ) ) );
    board->Add( shape );

    PDN_EXTRACTED ex = extractPlus( *board );

    const PDN_LAYER_GEOMETRY* front = layerOf( ex, F_Cu );
    BOOST_REQUIRE( front );
    BOOST_CHECK_EQUAL( front->m_Copper.OutlineCount(), 1 );
    BOOST_CHECK_CLOSE( copperAreaMm2( ex, F_Cu ), 520.0 + 12.5, 0.5 );
}


BOOST_AUTO_TEST_CASE( ViaLandingsAndBarrel )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeViaBoard( 1 );
    PDN_EXTRACTED          ex = extractPlus( *board );

    BOOST_REQUIRE_EQUAL( ex.m_Barrels.size(), 1u );
    const PDN_BARREL& barrel = ex.m_Barrels.front();
    BOOST_CHECK_CLOSE( barrel.m_ConductanceS, 1.0 / 1.338791e-3, 1e-4 );

    auto [layerA, anchorA] = findAnchor( ex, barrel.m_AnchorA );
    auto [layerB, anchorB] = findAnchor( ex, barrel.m_AnchorB );
    BOOST_REQUIRE( anchorA && anchorB );
    BOOST_CHECK_EQUAL( layerA, F_Cu );
    BOOST_CHECK_EQUAL( layerB, B_Cu );
    BOOST_CHECK( barrel.m_Pos == VECTOR2I( 0, 0 ) );
    BOOST_CHECK( barrel.m_Item != niluuid );
}


BOOST_AUTO_TEST_CASE( RefillCheckUpToDate )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    const int              net = board->FindNet( wxS( "+3V3" ) )->GetNetCode();
    bool                   aborted = true;

    BOOST_CHECK( PdnRefillNetZones( *board, { net }, nullptr, nullptr, &aborted ).empty() );
    BOOST_CHECK( !aborted );
}


BOOST_AUTO_TEST_CASE( RefillCheckFindsFillChangedByTrack )
{
    // A track of another net through the pour: the fill is out of date, but nothing flags
    // the zone (KiCad sets NeedRefill only when the zone itself is edited)
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    const int              net = board->FindNet( wxS( "+3V3" ) )->GetNetCode();
    ZONE*                  zone = board->Zones().front();
    const double           before = zone->GetFilledPolysList( F_Cu )->Area();

    NETINFO_ITEM* sig = new NETINFO_ITEM( board.get(), wxS( "SIG" ) );
    board->Add( sig );

    PCB_TRACK* track = new PCB_TRACK( board.get() );
    track->SetLayer( F_Cu );
    track->SetStart( VECTOR2I( pcbIUScale.mmToIU( 20 ), pcbIUScale.mmToIU( 5 ) ) );
    track->SetEnd( VECTOR2I( pcbIUScale.mmToIU( 30 ), pcbIUScale.mmToIU( 5 ) ) );
    track->SetWidth( pcbIUScale.mmToIU( 0.25 ) );
    track->SetNetCode( sig->GetNetCode() );
    board->Add( track );
    board->BuildConnectivity();
    BOOST_REQUIRE( !zone->NeedRefill() );

    bool aborted = true;

    // Only the zones of the nets asked for are checked
    BOOST_CHECK( PdnRefillNetZones( *board, { sig->GetNetCode() }, nullptr, nullptr, &aborted ).empty() );

    const std::vector<KIID> stale = PdnRefillNetZones( *board, { net }, nullptr, nullptr, &aborted );
    BOOST_CHECK( !aborted );
    BOOST_REQUIRE_EQUAL( stale.size(), 1u );
    BOOST_CHECK( stale.front() == zone->m_Uuid );

    // Without a commit the refill stays on the board
    BOOST_CHECK_LT( zone->GetFilledPolysList( F_Cu )->Area(), before );
}

BOOST_AUTO_TEST_SUITE_END()
