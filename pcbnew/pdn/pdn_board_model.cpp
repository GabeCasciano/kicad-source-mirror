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

#include <pdn/pdn_board_model.h>
#include <pdn/pdn_point_locator.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>

#include <base_units.h>
#include <board.h>
#include <board_design_settings.h>
#include <board_stackup_manager/board_stackup.h>
#include <convert_basic_shapes_to_polygon.h>
#include <footprint.h>
#include <geometry/shape_segment.h>
#include <pad.h>
#include <pcb_shape.h>
#include <pcb_track.h>
#include <progress_reporter.h>
#include <zone.h>
#include <zone_filler.h>


namespace
{

/// The stackup's copper layers, top to bottom
std::vector<PCB_LAYER_ID> copperOrder( const BOARD_STACKUP& aStackup )
{
    std::vector<PCB_LAYER_ID> order;

    for( const BOARD_STACKUP_ITEM* item : aStackup.GetList() )
    {
        if( item->GetType() == BS_ITEM_TYPE_COPPER && IsCopperLayer( item->GetBrdLayerId() ) )
            order.push_back( item->GetBrdLayerId() );
    }

    return order;
}


double itemThicknessIu( const BOARD_STACKUP_ITEM* aItem )
{
    double total = 0.0;

    for( int sub = 0; sub < std::max( 1, aItem->GetSublayersCount() ); ++sub )
        total += aItem->GetThickness( sub );

    return total;
}

} // namespace


double PdnCopperSpanMm( const BOARD_STACKUP& aStackup, PCB_LAYER_ID aA, PCB_LAYER_ID aB )
{
    if( aA == aB )
        return 0.0;

    double total = 0.0;
    int    found = 0;

    for( const BOARD_STACKUP_ITEM* item : aStackup.GetList() )
    {
        const BOARD_STACKUP_ITEM_TYPE type = item->GetType();

        if( type == BS_ITEM_TYPE_COPPER )
        {
            const PCB_LAYER_ID layer = item->GetBrdLayerId();

            if( layer == aA || layer == aB )
            {
                total += itemThicknessIu( item ) / 2.0;

                if( ++found == 2 )
                    break;
            }
            else if( found == 1 )
            {
                total += itemThicknessIu( item );
            }
        }
        else if( type == BS_ITEM_TYPE_DIELECTRIC && found == 1 )
        {
            total += itemThicknessIu( item );
        }
    }

    return found == 2 ? pcbIUScale.IUTomm( total ) : 0.0;
}


std::vector<PDN_BARREL_SEGMENT> PdnBarrelSegments( const BOARD_ITEM& aViaOrPad, const BOARD_STACKUP& aStackup,
                                                   const LSET& aLandedLayers, double aRhoOhmM, double aPlatingMm )
{
    std::vector<PDN_BARREL_SEGMENT> segments;
    const std::vector<PCB_LAYER_ID> order = copperOrder( aStackup );
    std::vector<PCB_LAYER_ID>       span;
    double                          perimeterMm = 0.0;
    std::function<bool( PCB_LAYER_ID )> machined;
    const double                    t = aPlatingMm;

    if( aViaOrPad.Type() == PCB_VIA_T )
    {
        const PCB_VIA& via = static_cast<const PCB_VIA&>( aViaOrPad );
        PCB_LAYER_ID   top = UNDEFINED_LAYER;
        PCB_LAYER_ID   bottom = UNDEFINED_LAYER;

        via.LayerPair( &top, &bottom );

        auto first = std::find( order.begin(), order.end(), top );
        auto last = std::find( order.begin(), order.end(), bottom );

        if( first == order.end() || last == order.end() )
            return segments;

        if( first > last )
            std::swap( first, last );

        span.assign( first, last + 1 );
        perimeterMm = M_PI * ( pcbIUScale.IUTomm( via.GetDrillValue() ) + t );
        machined = [&via]( PCB_LAYER_ID aLayer ) { return via.IsBackdrilledOrPostMachined( aLayer ); };
    }
    else if( aViaOrPad.Type() == PCB_PAD_T )
    {
        const PAD& pad = static_cast<const PAD&>( aViaOrPad );

        if( pad.GetAttribute() != PAD_ATTRIB::PTH || !pad.HasHole() )
            return segments;

        const LSET padLayers = pad.GetLayerSet();

        for( PCB_LAYER_ID layer : order )
        {
            if( padLayers.Contains( layer ) )
                span.push_back( layer );
        }

        const double sx = pcbIUScale.IUTomm( pad.GetDrillSizeX() );
        const double sy = pcbIUScale.IUTomm( pad.GetDrillSizeY() );
        const double w = std::min( sx, sy );
        const double l = std::max( sx, sy );

        perimeterMm = M_PI * ( w + t ) + 2.0 * ( l - w );
        machined = [&pad]( PCB_LAYER_ID aLayer ) { return pad.IsBackdrilledOrPostMachined( aLayer ); };
    }
    else
    {
        return segments;
    }

    if( perimeterMm <= 0.0 || t <= 0.0 )
        return segments;

    std::vector<size_t> landed;

    for( size_t i = 0; i < span.size(); ++i )
    {
        if( aLandedLayers.Contains( span[i] ) )
            landed.push_back( i );
    }

    const double rhoOhmMm = aRhoOhmM * 1e3;

    for( size_t k = 0; k + 1 < landed.size(); ++k )
    {
        bool removed = false;

        for( size_t i = landed[k]; i <= landed[k + 1]; ++i )
            removed |= machined( span[i] );

        if( removed )
            continue;

        PDN_BARREL_SEGMENT seg;
        seg.m_Top = span[landed[k]];
        seg.m_Bottom = span[landed[k + 1]];
        seg.m_SpanMm = PdnCopperSpanMm( aStackup, seg.m_Top, seg.m_Bottom );
        seg.m_ResistanceOhm = rhoOhmMm * seg.m_SpanMm / ( perimeterMm * t );
        segments.push_back( seg );
    }

    return segments;
}


namespace
{

constexpr double COPPER_ERROR_MM = 0.01;    ///< Chord error for round copper (inside the shape)
constexpr double ANCHOR_ERROR_MM = 0.002;   ///< Chord error for via and hole landing discs
constexpr double PROBE_FACTOR = 0.9;        ///< Landing probes sit this far out on the disc


/// A plated hole's outer plating outline: the hole axis and its radius plus the plating.
struct LANDING
{
    const BOARD_ITEM* m_Item = nullptr;
    VECTOR2I          m_Pos;
    SEG               m_Axis;
    int               m_Radius = 0;
    LSET              m_Span;
};


/// The landing's axis ends, and eight points around each end, just inside the outline
std::vector<VECTOR2I> landingProbes( const LANDING& aLanding )
{
    std::vector<VECTOR2I> probes = { aLanding.m_Axis.A };
    const double          r = PROBE_FACTOR * aLanding.m_Radius;

    if( aLanding.m_Axis.B != aLanding.m_Axis.A )
        probes.push_back( aLanding.m_Axis.B );

    for( const VECTOR2I& end : std::vector<VECTOR2I>( probes ) )
    {
        for( int k = 0; k < 8; ++k )
        {
            const double a = k * M_PI / 4.0;
            probes.push_back( end + VECTOR2I( KiROUND( r * std::cos( a ) ), KiROUND( r * std::sin( a ) ) ) );
        }
    }

    return probes;
}

} // namespace


PDN_EXTRACTED PdnExtractNet( const BOARD& aBoard, int aNetCode, const std::set<KIID>& aPortPads,
                             double aRhoOhmM, double aPlatingMm )
{
    PDN_EXTRACTED                out;
    const BOARD_DESIGN_SETTINGS& bds = aBoard.GetDesignSettings();
    const BOARD_STACKUP          stackup = aBoard.GetStackupOrDefault();
    const LSET                   boardCopper = aBoard.GetEnabledLayers() & LSET::AllCuMask();
    const int                    copperError = pcbIUScale.mmToIU( COPPER_ERROR_MM );
    const int                    anchorError = pcbIUScale.mmToIU( ANCHOR_ERROR_MM );
    const double                 plating = aPlatingMm > 0.0 ? aPlatingMm
                                                            : pcbIUScale.IUTomm( bds.GetHolePlatingThickness() );

    // Copper layers top to bottom, with their thickness
    std::vector<std::pair<PCB_LAYER_ID, double>> layers;

    for( const BOARD_STACKUP_ITEM* item : stackup.GetList() )
    {
        const PCB_LAYER_ID layer = item->GetBrdLayerId();

        if( item->GetType() == BS_ITEM_TYPE_COPPER && boardCopper.Contains( layer ) )
            layers.emplace_back( layer, pcbIUScale.IUTomm( itemThicknessIu( item ) ) );
    }

    for( PCB_LAYER_ID layer : boardCopper.CuStack() )
    {
        auto known = [&]( const auto& aEntry ) { return aEntry.first == layer; };

        if( std::none_of( layers.begin(), layers.end(), known ) )
            layers.emplace_back( layer, 0.035 );
    }

    // The net's items
    std::vector<const PCB_TRACK*> tracks;
    std::vector<const PCB_VIA*>   vias;
    std::vector<const PAD*>       pads;
    std::vector<const PCB_SHAPE*> shapes;
    std::vector<const ZONE*>      zones;

    for( const PCB_TRACK* track : aBoard.Tracks() )
    {
        if( track->GetNetCode() != aNetCode )
            continue;

        if( track->Type() == PCB_VIA_T )
            vias.push_back( static_cast<const PCB_VIA*>( track ) );
        else
            tracks.push_back( track );
    }

    auto takeShape = [&]( const BOARD_ITEM* aItem )
    {
        if( aItem->Type() != PCB_SHAPE_T )
            return;

        const PCB_SHAPE* shape = static_cast<const PCB_SHAPE*>( aItem );

        if( shape->GetNetCode() == aNetCode && shape->IsOnCopperLayer() )
            shapes.push_back( shape );
    };

    auto takeZone = [&]( const ZONE* aZone )
    {
        if( !aZone->GetIsRuleArea() && aZone->GetNetCode() == aNetCode )
            zones.push_back( aZone );
    };

    for( const BOARD_ITEM* item : aBoard.Drawings() )
        takeShape( item );

    for( const ZONE* zone : aBoard.Zones() )
        takeZone( zone );

    for( const FOOTPRINT* fp : aBoard.Footprints() )
    {
        for( const PAD* pad : fp->Pads() )
        {
            if( pad->GetNetCode() == aNetCode )
                pads.push_back( pad );
        }

        for( const BOARD_ITEM* item : fp->GraphicalItems() )
            takeShape( item );

        for( const ZONE* zone : fp->Zones() )
            takeZone( zone );
    }

    for( const ZONE* zone : zones )
    {
        if( zone->NeedRefill() || !zone->IsFilled() )
            out.m_StaleZones.push_back( zone->m_Uuid );
    }

    // Copper per layer
    std::map<PCB_LAYER_ID, size_t> layerIndex;

    for( const auto& [layer, thicknessMm] : layers )
    {
        SHAPE_POLY_SET copper;

        for( const PCB_TRACK* track : tracks )
        {
            if( track->IsOnLayer( layer ) )
                track->TransformShapeToPolygon( copper, layer, 0, copperError, ERROR_INSIDE );
        }

        for( const PCB_VIA* via : vias )
        {
            if( via->IsOnLayer( layer ) && via->FlashLayer( layer ) )
                via->TransformShapeToPolygon( copper, layer, 0, copperError, ERROR_INSIDE );
        }

        for( const PAD* pad : pads )
        {
            if( pad->IsOnLayer( layer ) && pad->FlashLayer( layer ) )
                pad->TransformShapeToPolygon( copper, layer, 0, copperError, ERROR_INSIDE );
        }

        for( const PCB_SHAPE* shape : shapes )
        {
            if( shape->IsOnLayer( layer ) )
                shape->TransformShapeToPolygon( copper, layer, 0, copperError, ERROR_INSIDE );
        }

        for( const ZONE* zone : zones )
        {
            if( !zone->IsOnLayer( layer ) || !zone->HasFilledPolysForLayer( layer ) )
                continue;

            SHAPE_POLY_SET fill = *zone->GetFilledPolysList( layer );
            fill.Unfracture();
            copper.Append( fill );
        }

        copper.ClearArcs();
        copper.Simplify();

        if( copper.OutlineCount() == 0 )
            continue;

        PDN_LAYER_GEOMETRY geometry;
        geometry.m_Layer = layer;
        geometry.m_ThicknessMm = thicknessMm;
        geometry.m_Copper = std::move( copper );
        layerIndex[layer] = out.m_Layers.size();
        out.m_Layers.push_back( std::move( geometry ) );
    }

    int nextAnchor = 0;

    // Port pads: the pad shape on each layer it is flashed on
    for( const PAD* pad : pads )
    {
        if( !aPortPads.count( pad->m_Uuid ) )
            continue;

        PDN_TERMINAL terminal;
        terminal.m_Pad = pad->GetNumber();

        for( const auto& [layer, thicknessMm] : layers )
        {
            if( !layerIndex.count( layer ) || !pad->IsOnLayer( layer ) || !pad->FlashLayer( layer ) )
                continue;

            PDN_ANCHOR anchor;
            anchor.m_Id = nextAnchor++;
            // The same polygon as the pad's copper: where the pad edge is the copper edge (thermal
            // relief, a pad off any pour) a finer outline would bulge out between the copper's
            // chord vertices and cross it.
            pad->TransformShapeToPolygon( anchor.m_Shape, layer, 0, copperError, ERROR_INSIDE );
            anchor.m_Shape.ClearArcs();
            anchor.m_Shape.Simplify();
            terminal.m_Anchors.push_back( anchor.m_Id );
            out.m_Layers[layerIndex.at( layer )].m_Anchors.push_back( std::move( anchor ) );
        }

        out.m_PortPads[pad->m_Uuid] = std::move( terminal );
    }

    // Via and (non-port) plated through-hole landings and their barrels
    const int       platingIu = pcbIUScale.mmToIU( plating );
    std::vector<LANDING> landings;

    for( const PCB_VIA* via : vias )
    {
        LANDING landing;
        landing.m_Item = via;
        landing.m_Pos = via->GetPosition();
        landing.m_Axis = SEG( landing.m_Pos, landing.m_Pos );
        landing.m_Radius = via->GetDrillValue() / 2 + platingIu;
        landing.m_Span = via->GetLayerSet() & boardCopper;
        landings.push_back( landing );
    }

    for( const PAD* pad : pads )
    {
        if( aPortPads.count( pad->m_Uuid ) || pad->GetAttribute() != PAD_ATTRIB::PTH || !pad->HasHole() )
            continue;

        std::shared_ptr<SHAPE_SEGMENT> hole = pad->GetEffectiveHoleShape();

        if( !hole )
            continue;

        LANDING landing;
        landing.m_Item = pad;
        landing.m_Pos = pad->GetPosition();
        landing.m_Axis = hole->GetSeg();
        landing.m_Radius = hole->GetWidth() / 2 + platingIu;
        landing.m_Span = pad->GetLayerSet() & boardCopper;
        landings.push_back( landing );
    }

    std::map<PCB_LAYER_ID, std::unique_ptr<PDN_POINT_LOCATOR>> locators;

    auto locator = [&]( PCB_LAYER_ID aLayer ) -> const PDN_POINT_LOCATOR&
    {
        std::unique_ptr<PDN_POINT_LOCATOR>& entry = locators[aLayer];

        if( !entry )
            entry = std::make_unique<PDN_POINT_LOCATOR>( out.m_Layers[layerIndex.at( aLayer )].m_Copper );

        return *entry;
    };

    for( const LANDING& landing : landings )
    {
        const std::vector<VECTOR2I> probes = landingProbes( landing );
        LSET                        landed;

        for( const auto& [layer, thicknessMm] : layers )
        {
            if( !landing.m_Span.Contains( layer ) || !layerIndex.count( layer ) )
                continue;

            const PDN_POINT_LOCATOR& copper = locator( layer );

            if( std::all_of( probes.begin(), probes.end(),
                             [&]( const VECTOR2I& p ) { return copper.Contains( p ); } ) )
            {
                landed.set( layer );
            }
        }

        const std::vector<PDN_BARREL_SEGMENT> segments =
                PdnBarrelSegments( *landing.m_Item, stackup, landed, aRhoOhmM, plating );

        std::map<PCB_LAYER_ID, int> anchorOn;

        auto anchorFor = [&]( PCB_LAYER_ID aLayer )
        {
            auto it = anchorOn.find( aLayer );

            if( it != anchorOn.end() )
                return it->second;

            PDN_ANCHOR anchor;
            anchor.m_Id = nextAnchor++;

            if( landing.m_Axis.A == landing.m_Axis.B )
            {
                TransformCircleToPolygon( anchor.m_Shape, landing.m_Axis.A, landing.m_Radius, anchorError,
                                          ERROR_INSIDE );
            }
            else
            {
                TransformOvalToPolygon( anchor.m_Shape, landing.m_Axis.A, landing.m_Axis.B, 2 * landing.m_Radius,
                                        anchorError, ERROR_INSIDE );
            }

            anchorOn[aLayer] = anchor.m_Id;
            out.m_Layers[layerIndex.at( aLayer )].m_Anchors.push_back( std::move( anchor ) );
            return anchorOn[aLayer];
        };

        for( const PDN_BARREL_SEGMENT& segment : segments )
        {
            if( segment.m_ResistanceOhm <= 0.0 )
                continue;

            PDN_BARREL barrel;
            barrel.m_AnchorA = anchorFor( segment.m_Top );
            barrel.m_AnchorB = anchorFor( segment.m_Bottom );
            barrel.m_ConductanceS = 1.0 / segment.m_ResistanceOhm;
            barrel.m_Item = landing.m_Item->m_Uuid;
            barrel.m_Pos = landing.m_Pos;
            out.m_Barrels.push_back( barrel );
        }
    }

    return out;
}


std::vector<KIID> PdnRefillNetZones( BOARD& aBoard, const std::set<int>& aNetCodes, COMMIT* aCommit,
                                     PROGRESS_REPORTER* aReporter, bool* aAborted )
{
    if( aAborted )
        *aAborted = false;

    std::vector<ZONE*> zones;

    for( ZONE* zone : aBoard.Zones() )
    {
        if( !zone->GetIsRuleArea() && zone->IsOnCopperLayer() && aNetCodes.count( zone->GetNetCode() ) )
            zones.push_back( zone );
    }

    if( zones.empty() )
        return {};

    // The fill as it is, then as the board makes it now
    std::map<std::pair<ZONE*, PCB_LAYER_ID>, HASH_128> before;

    for( ZONE* zone : zones )
    {
        for( PCB_LAYER_ID layer : zone->GetLayerSet() )
        {
            zone->BuildHashValue( layer );
            before[{ zone, layer }] = zone->GetHashValue( layer );
        }
    }

    ZONE_FILLER filler( &aBoard, aCommit );

    if( aReporter )
        filler.SetProgressReporter( aReporter );

    std::vector<KIID> stale;

    if( !filler.Fill( zones, false, nullptr ) )
    {
        if( aAborted )
            *aAborted = true;

        for( ZONE* zone : zones )
            stale.push_back( zone->m_Uuid );

        return stale;
    }

    for( ZONE* zone : zones )
    {
        bool changed = false;

        for( PCB_LAYER_ID layer : zone->GetLayerSet() )
        {
            zone->BuildHashValue( layer );
            changed |= zone->GetHashValue( layer ) != before[{ zone, layer }];
        }

        if( changed )
            stale.push_back( zone->m_Uuid );
    }

    return stale;
}


std::string PdnStackupKey( const BOARD& aBoard )
{
    // Layer order and every thickness: copper sheets and barrel spans
    const BOARD_STACKUP stackup = aBoard.GetStackupOrDefault();
    std::string         key = std::to_string( aBoard.GetCopperLayerCount() );

    for( const BOARD_STACKUP_ITEM* item : stackup.GetList() )
    {
        if( !item->IsEnabled() )
            continue;

        key += ";" + std::to_string( (int) item->GetType() ) + ":" + std::to_string( (int) item->GetBrdLayerId() );

        for( int sub = 0; sub < std::max( 1, item->GetSublayersCount() ); ++sub )
            key += "," + std::to_string( item->GetThickness( sub ) );
    }

    return key;
}
