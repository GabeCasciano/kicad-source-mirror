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
 * along with this program; if not, you may find one here:
 * http://www.gnu.org/licenses/old-licenses/gpl-2.0.html
 * or you may search the http://www.gnu.org website for the version 2 license,
 * or you may write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA
 */

#include "pns_route_script.h"

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <board.h>
#include <board_design_settings.h>
#include <drc/drc_engine.h>
#include <drc/drc_item.h>
#include <footprint.h>
#include <lset.h>
#include <netinfo.h>
#include <pad.h>
#include <pcb_track.h>
#include <router/pns_arc.h>
#include <router/pns_item.h>
#include <router/pns_kicad_iface.h>
#include <router/pns_line.h>
#include <router/pns_placement_algo.h>
#include <router/pns_router.h>
#include <router/pns_segment.h>
#include <router/pns_sizes_settings.h>
#include <router/pns_solid.h>
#include <router/pns_via.h>

#include <algorithm>
#include <chrono>
#include <set>
#include <sstream>

namespace KI_TEST
{

namespace
{

std::string layerName( PCB_LAYER_ID aLayer )
{
    return LSET::Name( aLayer ).ToStdString();
}


/**
 * A router interface that builds the board items the commit would create (as
 * PNS_KICAD_IFACE::createBoardItem does, through the routing frame) without touching the board,
 * and logs every change.
 */
class RECORDING_IFACE : public PNS_KICAD_IFACE_BASE
{
public:
    explicit RECORDING_IFACE( ROUTE_RESULT& aResult ) : m_result( aResult ) {}

    void AddItem( PNS::ITEM* aItem ) override
    {
        std::unique_ptr<BOARD_ITEM> item = makeBoardItem( aItem );

        if( !item )
            return;

        m_result.log.push_back( "ADD " + DescribeBoardItem( item.get() ) );
        aItem->SetParent( item.get() );
        m_result.added.push_back( std::move( item ) );
    }

    void RemoveItem( PNS::ITEM* aItem ) override
    {
        BOARD_ITEM* parent = aItem->Parent();

        if( !parent || aItem->OfKind( PNS::ITEM::SOLID_T ) )
            return;

        m_result.log.push_back( "DEL " + DescribeBoardItem( parent ) );
        m_result.removed.push_back( parent );
    }

    void UpdateItem( PNS::ITEM* aItem ) override
    {
        BOARD_ITEM* parent = aItem->Parent();

        if( !parent || aItem->OfKind( PNS::ITEM::SOLID_T ) )
            return;

        std::unique_ptr<BOARD_ITEM> item = makeBoardItem( aItem );

        if( !item )
            return;

        m_result.log.push_back( "UPD " + DescribeBoardItem( item.get() ) );
        m_result.updated.emplace_back( parent, std::move( item ) );
    }

private:
    std::unique_ptr<BOARD_ITEM> makeBoardItem( PNS::ITEM* aItem )
    {
        NETINFO_ITEM* net = static_cast<NETINFO_ITEM*>( aItem->Net() );

        if( !net )
            net = NETINFO_LIST::OrphanedItem();

        switch( aItem->Kind() )
        {
        case PNS::ITEM::ARC_T:
        {
            PNS::ARC* arc = static_cast<PNS::ARC*>( aItem );
            SHAPE_ARC boardArc = m_frame.ArcToBoard( *static_cast<const SHAPE_ARC*>( arc->Shape( -1 ) ) );
            auto      track = std::make_unique<PCB_ARC>( m_board, &boardArc );

            track->SetWidth( arc->Width() );
            track->SetLayer( GetBoardLayerFromPNSLayer( arc->Layers().Start() ) );
            track->SetNet( net );
            return track;
        }

        case PNS::ITEM::SEGMENT_T:
        {
            PNS::SEGMENT* seg = static_cast<PNS::SEGMENT*>( aItem );
            auto          track = std::make_unique<PCB_TRACK>( m_board );

            track->SetStart( m_frame.ToBoard( seg->Seg().A ) );
            track->SetEnd( m_frame.ToBoard( seg->Seg().B ) );
            track->SetWidth( seg->Width() );
            track->SetLayer( GetBoardLayerFromPNSLayer( seg->Layers().Start() ) );
            track->SetNet( net );
            return track;
        }

        case PNS::ITEM::VIA_T:
        {
            PNS::VIA* via = static_cast<PNS::VIA*>( aItem );
            auto      boardVia = std::make_unique<PCB_VIA>( m_board );

            boardVia->SetPosition( m_frame.ToBoard( via->Pos() ) );
            boardVia->SetWidth( PADSTACK::ALL_LAYERS, via->Diameter( 0 ) );
            boardVia->SetDrill( via->Drill() );
            boardVia->SetNet( net );
            boardVia->SetViaType( via->ViaType() ); // MUST be before SetLayerPair()
            boardVia->SetLayerPair( GetBoardLayerFromPNSLayer( via->Layers().Start() ),
                                    GetBoardLayerFromPNSLayer( via->Layers().End() ) );
            return boardVia;
        }

        default:
            return nullptr;
        }
    }

    ROUTE_RESULT& m_result;
};


PAD* firstPadOf( BOARD& aBoard, const wxString& aRef )
{
    for( FOOTPRINT* fp : aBoard.Footprints() )
    {
        if( fp->GetReference() == aRef && !fp->Pads().empty() )
            return fp->Pads().front();
    }

    return nullptr;
}


/// A router chain (frame coordinates) in board coordinates, arcs kept as arcs.
SHAPE_LINE_CHAIN chainToBoard( const PNS::FRAME& aFrame, const SHAPE_LINE_CHAIN& aChain )
{
    SHAPE_LINE_CHAIN out;
    ssize_t          lastArc = -1;

    if( aChain.PointCount() == 1 )
        out.Append( aFrame.ToBoard( aChain.CPoint( 0 ) ) );

    for( int i = 0; i < aChain.SegmentCount(); i++ )
    {
        if( aChain.IsArcSegment( i ) )
        {
            ssize_t arcIndex = aChain.ArcIndex( i );

            if( arcIndex != lastArc )
                out.Append( aFrame.ArcToBoard( aChain.Arc( arcIndex ) ) );

            lastArc = arcIndex;
        }
        else
        {
            out.Append( aFrame.ToBoard( aChain.CPoint( i ) ) );
            out.Append( aFrame.ToBoard( aChain.CPoint( i + 1 ) ) );
            lastArc = -1;
        }
    }

    return out;
}

} // namespace


std::string DescribeBoardItem( const BOARD_ITEM* aItem )
{
    std::ostringstream out;

    switch( aItem->Type() )
    {
    case PCB_ARC_T:
    {
        const PCB_ARC* arc = static_cast<const PCB_ARC*>( aItem );
        out << "ARC " << arc->GetStart().x << " " << arc->GetStart().y << " " << arc->GetMid().x
            << " " << arc->GetMid().y << " " << arc->GetEnd().x << " " << arc->GetEnd().y
            << " w=" << arc->GetWidth() << " L=" << layerName( arc->GetLayer() );
        break;
    }

    case PCB_TRACE_T:
    {
        const PCB_TRACK* track = static_cast<const PCB_TRACK*>( aItem );
        out << "SEG " << track->GetStart().x << " " << track->GetStart().y << " "
            << track->GetEnd().x << " " << track->GetEnd().y << " w=" << track->GetWidth()
            << " L=" << layerName( track->GetLayer() );
        break;
    }

    case PCB_VIA_T:
    {
        const PCB_VIA* via = static_cast<const PCB_VIA*>( aItem );
        PCB_LAYER_ID   top = UNDEFINED_LAYER, bottom = UNDEFINED_LAYER;

        via->LayerPair( &top, &bottom );
        out << "VIA " << via->GetPosition().x << " " << via->GetPosition().y
            << " d=" << via->GetWidth( PADSTACK::ALL_LAYERS ) << " drill=" << via->GetDrillValue()
            << " L=" << layerName( top ) << "-" << layerName( bottom );
        break;
    }

    default:
        out << "ITEM " << aItem->GetClass().ToStdString() << " " << aItem->GetPosition().x << " "
            << aItem->GetPosition().y;
        break;
    }

    return out.str();
}


ROUTE_RESULT RunRouteScript( BOARD& aBoard, const ROUTE_SCRIPT& aScript, const ROUTE_OPTIONS& aOpts )
{
    ROUTE_RESULT result;

    PAD* startPad = firstPadOf( aBoard, aScript.startRef );
    PAD* endPad = firstPadOf( aBoard, aScript.endRef );
    BOOST_REQUIRE_MESSAGE( startPad && endPad, aScript.name << ": pads not found" );

    // The interface must outlive the router: ~ROUTER tears down nodes that still use the
    // interface's rule resolver.
    PNS::ROUTING_SETTINGS settings( nullptr, "" );
    RECORDING_IFACE       iface( result );
    PNS::ROUTER           router;

    settings.SetMode( aOpts.mode );
    settings.SetCornerMode( aOpts.corner );
    settings.SetAnyAngle( aOpts.anyAngle );
    settings.SetSmartPads( true );

    const VECTOR2I pivot( pcbIUScale.mmToIU( 3.3 ), pcbIUScale.mmToIU( 7.7 ) );

    iface.SetBoard( &aBoard );
    iface.SetRoutingFrame( EDA_ANGLE( aOpts.frameDeg, DEGREES_T ), pivot );
    router.SetInterface( &iface );
    router.ClearWorld();
    router.SyncWorld();
    router.LoadSettings( &settings );
    router.SetMode( PNS::PNS_MODE_ROUTE_SINGLE );

    const PNS::FRAME& frame = iface.RoutingFrame();

    PNS::ITEM* startItem = router.GetWorld()->FindItemByParent( startPad );
    PNS::ITEM* endItem = router.GetWorld()->FindItemByParent( endPad );
    BOOST_REQUIRE_MESSAGE( startItem && endItem, aScript.name << ": pads not in the router world" );

    PNS::SIZES_SETTINGS sizes( router.Sizes() );
    sizes.SetTrackWidth( aOpts.trackWidth );
    router.UpdateSizes( sizes );

    BOOST_REQUIRE_MESSAGE( router.StartRouting( frame.ToFrame( startPad->GetPosition() ), startItem,
                                                iface.GetPNSLayerFromBoardLayer( F_Cu ) ),
                           aScript.name << ": " << router.FailureReason() );

    const VECTOR2I endPos = endPad->GetPosition();
    VECTOR2I       cursor = startPad->GetPosition();
    std::optional<int> viaTarget;

    auto endItemAt =
            [&]( const VECTOR2I& aBoardPos ) -> PNS::ITEM*
            {
                return aBoardPos == endPos ? endItem : nullptr;
            };

    auto move =
            [&]( const VECTOR2I& aBoardPos )
            {
                cursor = aBoardPos;
                router.Move( frame.ToFrame( aBoardPos ), endItemAt( aBoardPos ) );
            };

    for( const ROUTE_STEP& step : aScript.steps )
    {
        if( !router.RoutingInProgress() )
            break;

        switch( step.kind )
        {
        case ROUTE_STEP::MOVE:
        {
            auto t0 = std::chrono::steady_clock::now();
            move( step.pos );
            auto t1 = std::chrono::steady_clock::now();

            result.moveMs.push_back( std::chrono::duration<double, std::milli>( t1 - t0 ).count() );

            result.planned.clear();
            const PNS::ITEM_SET traces = router.Placer()->Traces();

            for( const PNS::ITEM* item : traces.CItems() )
            {
                if( const PNS::LINE* line = dynamic_cast<const PNS::LINE*>( item ) )
                    result.planned.push_back( chainToBoard( frame, line->CLine() ) );
            }

            break;
        }

        case ROUTE_STEP::FIX:
        {
            const bool placingVia = router.IsPlacingVia();

            result.fixed = router.FixRoute( frame.ToFrame( step.pos ), endItemAt( step.pos ), false,
                                            false );

            if( !result.fixed )
            {
                // as ROUTER_TOOL: after a via, carry on on its other layer
                if( placingVia && viaTarget )
                    router.SwitchLayer( *viaTarget );

                move( step.pos );
            }

            break;
        }

        case ROUTE_STEP::FINISH:
            result.fixed = router.FixRoute( frame.ToFrame( endPos ), endItem, true, false );
            break;

        case ROUTE_STEP::VIA:
        {
            // as ROUTER_TOOL::handleLayerSwitch with a fixed 0.6/0.3 through via
            PNS::SIZES_SETTINGS viaSizes( router.Sizes() );
            viaTarget = iface.GetPNSLayerFromBoardLayer( step.layer );

            viaSizes.SetViaDiameter( pcbIUScale.mmToIU( 0.6 ) );
            viaSizes.SetViaDrill( pcbIUScale.mmToIU( 0.3 ) );
            viaSizes.SetViaType( VIATYPE::THROUGH );
            viaSizes.ClearLayerPairs();
            viaSizes.AddLayerPair( router.GetCurrentLayer(), *viaTarget );
            router.UpdateSizes( viaSizes );

            if( !router.IsPlacingVia() )
                router.ToggleViaPlacement();

            move( cursor );
            break;
        }

        case ROUTE_STEP::FLIP:
            router.FlipPosture();
            move( cursor );
            break;

        case ROUTE_STEP::UNFIX:
            if( std::optional<VECTOR2I> last = router.UndoLastSegment() )
                move( frame.ToBoard( *last ) );
            else
                move( cursor );

            break;

        case ROUTE_STEP::MODE:
            // as the router-mode actions: the head is not re-routed until the next Move
            settings.SetMode( step.mode );
            break;
        }
    }

    if( router.RoutingInProgress() )
        router.CommitRouting();

    router.StopRouting();

    std::sort( result.log.begin(), result.log.end() );
    return result;
}


ROUTE_RESULT RunDragScript( BOARD& aBoard, BOARD_ITEM* aItem, const VECTOR2I& aGrab,
                            const std::vector<VECTOR2I>& aMoves, const ROUTE_OPTIONS& aOpts )
{
    ROUTE_RESULT result;

    PNS::ROUTING_SETTINGS settings( nullptr, "" );
    RECORDING_IFACE       iface( result );
    PNS::ROUTER           router;

    settings.SetMode( aOpts.mode );
    settings.SetCornerMode( aOpts.corner );
    settings.SetAnyAngle( aOpts.anyAngle );

    const VECTOR2I pivot( pcbIUScale.mmToIU( 3.3 ), pcbIUScale.mmToIU( 7.7 ) );

    iface.SetBoard( &aBoard );
    iface.SetRoutingFrame( EDA_ANGLE( aOpts.frameDeg, DEGREES_T ), pivot );
    router.SetInterface( &iface );
    router.ClearWorld();
    router.SyncWorld();
    router.LoadSettings( &settings );

    const PNS::FRAME& frame = iface.RoutingFrame();
    PNS::ITEM*        item = router.GetWorld()->FindItemByParent( aItem );
    BOOST_REQUIRE_MESSAGE( item, "drag: item not in the router world" );

    if( !router.StartDragging( frame.ToFrame( aGrab ), item, PNS::DM_ANY ) )
        return result;

    VECTOR2I last = aGrab;

    for( const VECTOR2I& p : aMoves )
    {
        auto t0 = std::chrono::steady_clock::now();
        router.Move( frame.ToFrame( p ), nullptr );
        auto t1 = std::chrono::steady_clock::now();

        result.moveMs.push_back( std::chrono::duration<double, std::milli>( t1 - t0 ).count() );
        last = p;
    }

    result.fixed = router.FixRoute( frame.ToFrame( last ), nullptr, false, false );

    if( router.RoutingInProgress() )
        router.StopRouting();

    std::sort( result.log.begin(), result.log.end() );
    return result;
}


void ApplyToBoard( BOARD& aBoard, ROUTE_RESULT& aResult )
{
    std::set<BOARD_ITEM*> gone;

    for( BOARD_ITEM* item : aResult.removed )
    {
        if( gone.insert( item ).second )
        {
            aBoard.Remove( item );
            delete item;
        }
    }

    for( auto& [old, replacement] : aResult.updated )
    {
        if( gone.insert( old ).second )
        {
            aBoard.Remove( old );
            delete old;
        }

        aBoard.Add( replacement.release() );
    }

    for( std::unique_ptr<BOARD_ITEM>& item : aResult.added )
        aBoard.Add( item.release() );

    aResult.removed.clear();
    aResult.updated.clear();
    aResult.added.clear();

    aBoard.BuildConnectivity();
}


std::vector<std::shared_ptr<DRC_ITEM>> CopperDrc( BOARD& aBoard )
{
    static const std::set<int> copperCodes = { DRCE_CLEARANCE,       DRCE_HOLE_CLEARANCE,
                                               DRCE_EDGE_CLEARANCE,  DRCE_SHORTING_ITEMS,
                                               DRCE_TRACKS_CROSSING, DRCE_ALLOWED_ITEMS };

    std::vector<std::shared_ptr<DRC_ITEM>> violations;
    BOARD_DESIGN_SETTINGS&                 bds = aBoard.GetDesignSettings();

    BOOST_REQUIRE( bds.m_DRCEngine );

    bds.m_DRCEngine->SetViolationHandler(
            [&]( const std::shared_ptr<DRC_ITEM>& aItem, const VECTOR2I& aPos, int aLayer,
                 const std::function<void( PCB_MARKER* )>& aPathGenerator )
            {
                if( copperCodes.count( aItem->GetErrorCode() ) )
                    violations.push_back( aItem );
            } );

    bds.m_DRCEngine->RunTests( EDA_UNITS::MM, true, false );
    bds.m_DRCEngine->ClearViolationHandler();

    return violations;
}

} // namespace KI_TEST
