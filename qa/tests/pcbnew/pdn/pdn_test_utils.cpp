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

#include "pdn_test_utils.h"

#include <cmath>

#include <base_units.h>
#include <board.h>
#include <board_design_settings.h>
#include <board_stackup_manager/board_stackup.h>
#include <footprint.h>
#include <geometry/geometry_utils.h>
#include <netinfo.h>
#include <pad.h>
#include <pcb_shape.h>
#include <pcb_track.h>
#include <zone.h>
#include <pcbnew_utils/board_test_utils.h>


namespace PDN_TEST
{

static VECTOR2I toIu( double aXmm, double aYmm )
{
    return VECTOR2I( pcbIUScale.mmToIU( aXmm ), pcbIUScale.mmToIU( aYmm ) );
}


void SetStackup( BOARD& aBoard, STACKUP aStackup )
{
    const int                 layers = aStackup == STACKUP::S2 ? 2 : 4;
    const std::vector<double> dielectricsMm = aStackup == STACKUP::S2 ? std::vector<double>{ 1.53 }
                                                                      : std::vector<double>{ 0.2, 1.0, 0.2 };

    BOARD_DESIGN_SETTINGS& bds = aBoard.GetDesignSettings();
    aBoard.SetCopperLayerCount( layers );
    bds.GetStackupDescriptor().BuildDefaultStackupList( &bds, layers );
    bds.m_HasStackup = true;

    size_t dielectric = 0;

    for( BOARD_STACKUP_ITEM* item : bds.GetStackupDescriptor().GetList() )
    {
        if( item->GetType() == BS_ITEM_TYPE_COPPER )
        {
            item->SetThickness( pcbIUScale.mmToIU( T35 ) );
        }
        else if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC )
        {
            for( int sub = 1; sub < item->GetSublayersCount(); ++sub )
                item->SetThickness( 0, sub );

            item->SetThickness( pcbIUScale.mmToIU( dielectricsMm.at( dielectric++ ) ), 0 );
        }
    }

    bds.SetBoardThickness( bds.GetStackupDescriptor().BuildBoardThicknessFromStackup() );
}


SHAPE_POLY_SET Rect( double aX0, double aY0, double aX1, double aY1 )
{
    SHAPE_POLY_SET poly;
    poly.NewOutline();
    poly.Append( toIu( aX0, aY0 ) );
    poly.Append( toIu( aX1, aY0 ) );
    poly.Append( toIu( aX1, aY1 ) );
    poly.Append( toIu( aX0, aY1 ) );
    return poly;
}


static SHAPE_LINE_CHAIN circleChain( const VECTOR2D& aCentreMm, double aRadiusMm, int aSegments )
{
    SHAPE_LINE_CHAIN chain;

    for( int i = 0; i < aSegments; ++i )
    {
        double a = 2.0 * M_PI * i / aSegments;
        chain.Append( toIu( aCentreMm.x + aRadiusMm * std::cos( a ), aCentreMm.y + aRadiusMm * std::sin( a ) ) );
    }

    chain.SetClosed( true );
    return chain;
}


SHAPE_POLY_SET Disc( const VECTOR2D& aCentreMm, double aRadiusMm, int aSegments )
{
    SHAPE_POLY_SET poly;
    poly.AddOutline( circleChain( aCentreMm, aRadiusMm, aSegments ) );
    return poly;
}


SHAPE_POLY_SET Ring( const VECTOR2D& aCentreMm, double aInnerMm, double aOuterMm, int aSegments )
{
    SHAPE_POLY_SET poly;
    poly.AddOutline( circleChain( aCentreMm, aOuterMm, aSegments ) );
    poly.AddHole( circleChain( aCentreMm, aInnerMm, aSegments ) );
    return poly;
}


PDN_LAYER_GEOMETRY StripLayer()
{
    PDN_LAYER_GEOMETRY layer;
    layer.m_Layer = F_Cu;
    layer.m_ThicknessMm = T35;
    layer.m_Copper = Rect( 0, 0, 52, 10 );
    layer.m_Anchors.push_back( { 0, Rect( 0, 0, 1, 10 ) } );
    layer.m_Anchors.push_back( { 1, Rect( 51, 0, 52, 10 ) } );
    return layer;
}


PDN_TERMINAL Terminal( int aAnchor, const wxString& aPad )
{
    PDN_TERMINAL terminal;
    terminal.m_Anchors.push_back( aAnchor );
    terminal.m_Pad = aPad;
    return terminal;
}


static PDN_PROBLEM oneSourceOneSink( PDN_LAYER_GEOMETRY aLayer )
{
    PDN_PROBLEM problem;
    problem.m_Net = wxS( "+3V3" );
    problem.m_ResistivityOhmM = RHO;
    problem.m_Layers.push_back( std::move( aLayer ) );

    PDN_SOURCE source;
    source.m_Label = wxS( "U1" );
    source.m_Volts = 3.3;
    source.m_Terminals.push_back( Terminal( 0 ) );
    problem.m_Sources.push_back( source );

    PDN_SINK sink;
    sink.m_Label = wxS( "U2" );
    sink.m_Amps = 1.0;
    sink.m_Terminals.push_back( Terminal( 1 ) );
    problem.m_Sinks.push_back( sink );

    return problem;
}


PDN_PROBLEM StripProblem()
{
    return oneSourceOneSink( StripLayer() );
}


PDN_PROBLEM AnnulusProblem()
{
    PDN_LAYER_GEOMETRY layer;
    layer.m_Layer = F_Cu;
    layer.m_ThicknessMm = T35;
    layer.m_Copper = Disc( VECTOR2D( 0, 0 ), 11.0 );
    layer.m_Anchors.push_back( { 0, Disc( VECTOR2D( 0, 0 ), 1.0 ) } );
    layer.m_Anchors.push_back( { 1, Ring( VECTOR2D( 0, 0 ), 10.0, 11.0 ) } );
    return oneSourceOneSink( std::move( layer ) );
}


PDN_PROBLEM LBendProblem()
{
    PDN_LAYER_GEOMETRY layer;
    layer.m_Layer = F_Cu;
    layer.m_ThicknessMm = T35;
    layer.m_Copper = Rect( 0, 0, 26, 5 );
    layer.m_Copper.BooleanAdd( Rect( 0, 0, 5, 26 ) );
    layer.m_Anchors.push_back( { 0, Rect( 25, 0, 26, 5 ) } );
    layer.m_Anchors.push_back( { 1, Rect( 0, 25, 5, 26 ) } );
    return oneSourceOneSink( std::move( layer ) );
}


PDN_PROBLEM TwoLayerBarrelProblem()
{
    PDN_LAYER_GEOMETRY front;
    front.m_Layer = F_Cu;
    front.m_ThicknessMm = T35;
    front.m_Copper = Rect( 0, 0, 52, 10 );
    front.m_Anchors.push_back( { 0, Rect( 0, 0, 1, 10 ) } );
    front.m_Anchors.push_back( { 1, Rect( 51, 0, 52, 10 ) } );

    PDN_LAYER_GEOMETRY back;
    back.m_Layer = B_Cu;
    back.m_ThicknessMm = T35;
    back.m_Copper = Rect( 0, 0, 52, 10 );
    back.m_Anchors.push_back( { 2, Rect( 51, 0, 52, 10 ) } );
    back.m_Anchors.push_back( { 3, Rect( 0, 0, 1, 10 ) } );

    PDN_PROBLEM problem = oneSourceOneSink( std::move( front ) );
    problem.m_Layers.push_back( std::move( back ) );
    problem.m_Sinks[0].m_Terminals = { Terminal( 3 ) };

    PDN_BARREL barrel;
    barrel.m_AnchorA = 1;
    barrel.m_AnchorB = 2;
    barrel.m_ConductanceS = 1.0 / 1.33879e-3;
    problem.m_Barrels.push_back( barrel );

    return problem;
}


std::vector<PDN_MESH> MeshProblem( const PDN_PROBLEM& aProblem, double aMaxEdgeMm, double aMinAngleDeg )
{
    PDN_MESH_OPTIONS opts;
    opts.m_MaxEdgeMm = aMaxEdgeMm;
    opts.m_MinAngleDeg = aMinAngleDeg;

    std::vector<PDN_MESH> meshes;

    for( const PDN_LAYER_GEOMETRY& layer : aProblem.m_Layers )
        meshes.push_back( PdnMeshLayer( layer, opts ) );

    return meshes;
}


PAD* AddSmdPad( BOARD& aBoard, const wxString& aRef, const VECTOR2D& aCentreMm, const VECTOR2D& aSizeMm,
                PCB_LAYER_ID aLayer, int aNetCode, const wxString& aNumber )
{
    const VECTOR2I pos = toIu( aCentreMm.x, aCentreMm.y );
    FOOTPRINT*     fp = nullptr;

    for( FOOTPRINT* existing : aBoard.Footprints() )
    {
        if( existing->GetReference() == aRef )
            fp = existing;
    }

    if( !fp )
    {
        fp = new FOOTPRINT( &aBoard );
        fp->SetReference( aRef );
        fp->SetPosition( pos );
        aBoard.Add( fp );
    }

    PAD* pad = new PAD( fp );
    pad->SetAttribute( PAD_ATTRIB::SMD );
    pad->SetShape( PADSTACK::ALL_LAYERS, PAD_SHAPE::RECTANGLE );
    pad->SetSize( PADSTACK::ALL_LAYERS, toIu( aSizeMm.x, aSizeMm.y ) );
    pad->SetLayerSet( aLayer == B_Cu ? LSET( { B_Cu, B_Mask, B_Paste } ) : LSET( { F_Cu, F_Mask, F_Paste } ) );
    pad->SetNumber( aNumber );
    pad->SetPosition( pos );
    pad->SetNetCode( aNetCode );
    fp->Add( pad );
    return pad;
}


ZONE* AddZone( BOARD& aBoard, PCB_LAYER_ID aLayer, int aNetCode, double aX0, double aY0, double aX1, double aY1,
               ZONE_CONNECTION aConnection )
{
    ZONE* zone = new ZONE( &aBoard );
    zone->SetLayer( aLayer );

    SHAPE_POLY_SET* outline = new SHAPE_POLY_SET( Rect( aX0, aY0, aX1, aY1 ) );
    zone->SetOutline( outline );
    zone->SetNetCode( aNetCode );
    zone->SetPadConnection( aConnection );
    aBoard.Add( zone );
    return zone;
}


static int addNet( BOARD& aBoard, const wxString& aName )
{
    NETINFO_ITEM* net = new NETINFO_ITEM( &aBoard, aName );
    aBoard.Add( net );
    return net->GetNetCode();
}


std::unique_ptr<BOARD> MakeStripBoard( ZONE_CONNECTION aConnection )
{
    std::unique_ptr<BOARD> board = std::make_unique<BOARD>();
    SetStackup( *board, STACKUP::S2 );

    const int net = addNet( *board, wxS( "+3V3" ) );

    AddZone( *board, F_Cu, net, 0, 0, 52, 10, aConnection );
    AddSmdPad( *board, wxS( "U1" ), VECTOR2D( 0.5, 5 ), VECTOR2D( 1, 10 ), F_Cu, net );
    AddSmdPad( *board, wxS( "U2" ), VECTOR2D( 51.5, 5 ), VECTOR2D( 1, 10 ), F_Cu, net );

    board->BuildConnectivity();
    KI_TEST::FillZones( board.get() );
    return board;
}


std::unique_ptr<BOARD> MakeViaBoard( int aVias )
{
    std::unique_ptr<BOARD> board = std::make_unique<BOARD>();
    SetStackup( *board, STACKUP::S2 );

    const int    net = addNet( *board, wxS( "+3V3" ) );
    const double size = aVias == 1 ? 1.0 : 2.0;

    AddSmdPad( *board, wxS( "U1" ), VECTOR2D( 0, 0 ), VECTOR2D( size, size ), F_Cu, net );
    AddSmdPad( *board, wxS( "U2" ), VECTOR2D( 0, 0 ), VECTOR2D( size, size ), B_Cu, net );

    std::vector<VECTOR2D> positions;

    if( aVias == 1 )
        positions = { VECTOR2D( 0, 0 ) };
    else
        positions = { VECTOR2D( -0.5, -0.5 ), VECTOR2D( 0.5, -0.5 ), VECTOR2D( -0.5, 0.5 ), VECTOR2D( 0.5, 0.5 ) };

    for( const VECTOR2D& p : positions )
    {
        PCB_VIA* via = new PCB_VIA( board.get() );
        via->SetPosition( toIu( p.x, p.y ) );
        via->SetViaType( VIATYPE::THROUGH );
        via->SetLayerPair( F_Cu, B_Cu );
        via->SetDrill( pcbIUScale.mmToIU( 0.3 ) );
        via->SetWidth( PADSTACK::ALL_LAYERS, pcbIUScale.mmToIU( 0.6 ) );
        via->SetNetCode( net );
        board->Add( via );
    }

    board->BuildConnectivity();
    return board;
}


std::unique_ptr<BOARD> MakeReturnStripBoard()
{
    std::unique_ptr<BOARD> board = std::make_unique<BOARD>();
    SetStackup( *board, STACKUP::S2 );

    const int power = addNet( *board, wxS( "+3V3" ) );
    const int gnd = addNet( *board, wxS( "GND" ) );

    AddZone( *board, F_Cu, power, 0, 0, 52, 10 );
    AddZone( *board, B_Cu, gnd, 0, 0, 52, 10 );
    AddSmdPad( *board, wxS( "U1" ), VECTOR2D( 0.5, 5 ), VECTOR2D( 1, 10 ), F_Cu, power, wxS( "1" ) );
    AddSmdPad( *board, wxS( "U1" ), VECTOR2D( 0.5, 5 ), VECTOR2D( 1, 10 ), B_Cu, gnd, wxS( "2" ) );
    AddSmdPad( *board, wxS( "U2" ), VECTOR2D( 51.5, 5 ), VECTOR2D( 1, 10 ), F_Cu, power, wxS( "1" ) );
    AddSmdPad( *board, wxS( "U2" ), VECTOR2D( 51.5, 5 ), VECTOR2D( 1, 10 ), B_Cu, gnd, wxS( "2" ) );

    board->BuildConnectivity();
    KI_TEST::FillZones( board.get() );
    return board;
}


std::unique_ptr<BOARD> MakeTwoPadSinkBoard()
{
    std::unique_ptr<BOARD> board = std::make_unique<BOARD>();
    SetStackup( *board, STACKUP::S2 );

    const int net = addNet( *board, wxS( "+3V3" ) );

    AddZone( *board, F_Cu, net, 0, 0, 52, 10 );
    AddSmdPad( *board, wxS( "U1" ), VECTOR2D( 0.5, 5 ), VECTOR2D( 1, 10 ), F_Cu, net );
    AddSmdPad( *board, wxS( "U2" ), VECTOR2D( 26, 5 ), VECTOR2D( 1, 10 ), F_Cu, net, wxS( "1" ) );
    AddSmdPad( *board, wxS( "U2" ), VECTOR2D( 51.5, 5 ), VECTOR2D( 1, 10 ), F_Cu, net, wxS( "2" ) );

    board->BuildConnectivity();
    KI_TEST::FillZones( board.get() );
    return board;
}


static void addVia( BOARD& aBoard, const VECTOR2D& aPosMm, int aNetCode )
{
    PCB_VIA* via = new PCB_VIA( &aBoard );
    via->SetPosition( toIu( aPosMm.x, aPosMm.y ) );
    via->SetViaType( VIATYPE::THROUGH );
    via->SetLayerPair( F_Cu, B_Cu );
    via->SetDrill( pcbIUScale.mmToIU( 0.3 ) );
    via->SetWidth( PADSTACK::ALL_LAYERS, pcbIUScale.mmToIU( 0.6 ) );
    via->SetNetCode( aNetCode );
    aBoard.Add( via );
}


std::unique_ptr<BOARD> MakePlaneBoard()
{
    std::unique_ptr<BOARD> board = std::make_unique<BOARD>();
    SetStackup( *board, STACKUP::S4 );

    const int power = addNet( *board, wxS( "+3V3" ) );
    const int gnd = addNet( *board, wxS( "GND" ) );

    // F.Cu: two halves and a neck
    ZONE* front = new ZONE( board.get() );
    front->SetLayer( F_Cu );
    SHAPE_POLY_SET* outline = new SHAPE_POLY_SET();
    outline->NewOutline();

    for( const auto& [x, y] : std::vector<std::pair<double, double>>{ { 0, 0 }, { 18, 0 }, { 18, 13.5 }, { 22, 13.5 },
                                                                    { 22, 0 }, { 40, 0 }, { 40, 30 }, { 22, 30 },
                                                                    { 22, 16.5 }, { 18, 16.5 }, { 18, 30 },
                                                                    { 0, 30 } } )
    {
        outline->Append( toIu( x, y ) );
    }

    front->SetOutline( outline );
    front->SetNetCode( power );
    front->SetPadConnection( ZONE_CONNECTION::FULL );
    board->Add( front );

    AddZone( *board, B_Cu, power, 0, 0, 40, 30 );
    AddZone( *board, In1_Cu, gnd, 0, 0, 40, 30 );

    for( double x : { 5.0, 13.0, 27.0, 35.0 } )
    {
        for( double y : { 4.0, 11.0, 19.0, 26.0 } )
            addVia( *board, VECTOR2D( x, y ), power );
    }

    for( double x : { 4.0, 9.0, 14.0, 26.0, 31.0, 36.0 } )
    {
        for( double y : { 7.5, 22.5 } )
            addVia( *board, VECTOR2D( x, y ), gnd );
    }

    AddSmdPad( *board, wxS( "U1" ), VECTOR2D( 1, 15 ), VECTOR2D( 2, 4 ), F_Cu, power );
    AddSmdPad( *board, wxS( "U2" ), VECTOR2D( 30, 15 ), VECTOR2D( 2, 2 ), F_Cu, power );
    AddSmdPad( *board, wxS( "U3" ), VECTOR2D( 38, 15 ), VECTOR2D( 2, 2 ), F_Cu, power );
    AddSmdPad( *board, wxS( "U4" ), VECTOR2D( 31, 27 ), VECTOR2D( 2, 2 ), F_Cu, power );

    PCB_SHAPE* edge = new PCB_SHAPE( board.get(), SHAPE_T::RECTANGLE );
    edge->SetStart( toIu( -2, -2 ) );
    edge->SetEnd( toIu( 42, 32 ) );
    edge->SetStroke( STROKE_PARAMS( pcbIUScale.mmToIU( 0.1 ) ) );
    edge->SetLayer( Edge_Cuts );
    board->Add( edge );

    board->BuildConnectivity();
    KI_TEST::FillZones( board.get() );
    return board;
}


PDN_PART_SETTINGS Part( const BOARD& aBoard, const wxString& aRef, double aValue, std::vector<wxString> aPads )
{
    PDN_PART_SETTINGS entry;
    entry.m_Ref = aRef;
    entry.m_Pads = std::move( aPads );
    entry.m_Value = aValue;

    for( const FOOTPRINT* fp : aBoard.Footprints() )
    {
        if( fp->GetReference() == aRef )
            entry.m_Uuid = fp->m_Uuid.AsString();
    }

    return entry;
}


PDN_ANALYSIS_SETTINGS StripSettings( const BOARD& aBoard, double aAmps )
{
    PDN_ANALYSIS_SETTINGS settings;
    settings.m_Name = wxS( "+3V3" );
    settings.m_Net = wxS( "+3V3" );
    settings.m_Sources.push_back( Part( aBoard, wxS( "U1" ), 3.3 ) );
    settings.m_Sinks.push_back( Part( aBoard, wxS( "U2" ), aAmps ) );
    return settings;
}


PDN_ANALYSIS_SETTINGS PlaneSettings( const BOARD& aBoard )
{
    PDN_ANALYSIS_SETTINGS settings;
    settings.m_Name = wxS( "3V3" );
    settings.m_Net = wxS( "+3V3" );
    settings.m_Sources.push_back( Part( aBoard, wxS( "U1" ), 3.3 ) );
    settings.m_Sinks.push_back( Part( aBoard, wxS( "U2" ), 0.5 ) );
    settings.m_Sinks.push_back( Part( aBoard, wxS( "U3" ), 1.0 ) );
    settings.m_Sinks.push_back( Part( aBoard, wxS( "U4" ), 1.5 ) );
    return settings;
}


PAD* FindPad( const BOARD& aBoard, const wxString& aRef, const wxString& aNumber )
{
    for( FOOTPRINT* fp : aBoard.Footprints() )
    {
        if( fp->GetReference() != aRef )
            continue;

        for( PAD* pad : fp->Pads() )
        {
            if( pad->GetNumber() == aNumber )
                return pad;
        }
    }

    return nullptr;
}

} // namespace PDN_TEST
