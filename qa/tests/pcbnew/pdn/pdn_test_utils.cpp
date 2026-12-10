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

} // namespace PDN_TEST
