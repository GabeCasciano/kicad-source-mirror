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
 * @file adjust_shape_tool.cpp
 * kicad-custom Adjust Shape: drawing a new edge for a polygon.  Part of DRAWING_TOOL, in its
 * own file to keep the changes to the upstream one small.
 */

#include <tools/drawing_tool.h>

#include <adjust_shape/adjust_shape_geometry.h>
#include <board.h>
#include <board_commit.h>
#include <collectors.h>
#include <gal/graphics_abstraction_layer.h>
#include <gal/painter.h>
#include <pcb_base_edit_frame.h>
#include <pcb_shape.h>
#include <preview_items/polygon_geom_manager.h>
#include <preview_items/polygon_item.h>
#include <scoped_set_reset.h>
#include <tool/tool_manager.h>
#include <tools/pcb_actions.h>
#include <tools/pcb_grid_helper.h>
#include <tools/pcb_selection_tool.h>
#include <tools/zone_filler_tool.h>
#include <view/view.h>
#include <view/view_controls.h>
#include <widgets/wx_infobar.h>
#include <zone.h>


namespace
{

/// A click this close to the edge ends the path there.
constexpr double FINISH_DISTANCE_PX = 10.0;

/// The longest time between the clicks of a double-click.
constexpr int DOUBLE_CLICK_MS = 500;


/// AdjustShape() reads the path from the geometry manager after each event.
class PATH_CLIENT : public POLYGON_GEOM_MANAGER::CLIENT
{
public:
    bool OnFirstPoint( POLYGON_GEOM_MANAGER& ) override { return true; }
    void OnGeometryChange( const POLYGON_GEOM_MANAGER& ) override {}
    void OnComplete( const POLYGON_GEOM_MANAGER& ) override {}
};


/// The outline of a zone or graphic polygon, or nullptr for anything that can't be adjusted.
const SHAPE_POLY_SET* adjustableOutline( const BOARD_ITEM* aItem )
{
    if( !aItem )
        return nullptr;

    if( aItem->Type() == PCB_ZONE_T )
    {
        const ZONE* zone = static_cast<const ZONE*>( aItem );
        return zone->IsTeardropArea() ? nullptr : zone->Outline();
    }

    if( aItem->Type() == PCB_SHAPE_T )
    {
        const PCB_SHAPE* shape = static_cast<const PCB_SHAPE*>( aItem );
        return shape->GetShape() == SHAPE_T::POLY ? &shape->GetPolyShape() : nullptr;
    }

    return nullptr;
}


void setOutline( BOARD_ITEM* aItem, const SHAPE_POLY_SET& aOutline )
{
    if( aItem->Type() == PCB_ZONE_T )
    {
        ZONE* zone = static_cast<ZONE*>( aItem );

        *zone->Outline() = aOutline;
        zone->HatchBorder();
        zone->SetNeedRefill( true );
    }
    else
    {
        PCB_SHAPE* shape = static_cast<PCB_SHAPE*>( aItem );

        shape->SetPolyShape( aOutline );
        shape->SetHatchingDirty();
    }
}


wxString refusal( ADJUST_SHAPE::RESULT aResult )
{
    switch( aResult )
    {
    case ADJUST_SHAPE::RESULT::CROSSES_ITSELF:
        return _( "The new outline would cross itself." );

    case ADJUST_SHAPE::RESULT::CROSSES_OTHER_EDGE:
        return _( "The path crosses another edge of this shape." );

    case ADJUST_SHAPE::RESULT::CUTS_TOO_MUCH:
        return _( "This would cut away more than half of the shape." );

    default:
        return _( "Start and finish at different points on the edge." );
    }
}


/// A closed contour as the open line that POLYGON_ITEM draws, ending where it starts.
SHAPE_LINE_CHAIN previewLine( const SHAPE_LINE_CHAIN& aContour )
{
    SHAPE_LINE_CHAIN line;

    for( const VECTOR2I& pt : aContour.CPoints() )
        line.Append( pt );

    line.Append( aContour.CPoint( 0 ) );
    return line;
}

} // namespace


bool DRAWING_TOOL::AdjustShapeJustFinished() const
{
    const wxLongLong elapsed = wxGetLocalTimeMillis() - m_adjustShapeFinished;

    return elapsed >= 0 && elapsed < DOUBLE_CLICK_MS;
}


int DRAWING_TOOL::AdjustShape( const TOOL_EVENT& aEvent )
{
    if( m_isFootprintEditor && !m_frame->GetModel() )
        return 0;

    if( m_inDrawingTool )
        return 0;

    REENTRANCY_GUARD guard( &m_inDrawingTool );

    PCB_SELECTION_TOOL*  selTool = m_toolMgr->GetTool<PCB_SELECTION_TOOL>();
    const PCB_SELECTION& selected = selTool->RequestSelection(
            []( const VECTOR2I& aPt, GENERAL_COLLECTOR& aCollector, PCB_SELECTION_TOOL* sTool )
            {
                for( int i = aCollector.GetCount() - 1; i >= 0; --i )
                {
                    if( !adjustableOutline( aCollector[i] ) )
                        aCollector.Remove( aCollector[i] );
                }

                sTool->FilterCollectorForLockedItems( aCollector );
            } );

    if( selTool->ReportFilteredLockedItems() )
        return 0;

    BOARD_ITEM*           item = selected.Size() == 1 ? dynamic_cast<BOARD_ITEM*>( selected.Front() )
                                                      : nullptr;
    const SHAPE_POLY_SET* outline = adjustableOutline( item );

    if( !outline )
    {
        wxBell();
        return 0;
    }

    const SHAPE_POLY_SET poly = ADJUST_SHAPE::PrepareForEdit( *outline );
    const LSET           layers = item->GetLayerSet();
    const COLOR4D        color = m_view->GetPainter()->GetSettings()->GetColor( item, item->GetLayer() );

    // The item could be replaced or deleted while the tool waits, so it is looked up again
    const KIID itemId = item->m_Uuid;

    auto findItem =
            [&]() -> BOARD_ITEM*
            {
                BOARD_ITEM* found = board()->ResolveItem( itemId, true );
                return adjustableOutline( found ) ? found : nullptr;
            };

    // Otherwise the point editor's handles, which are on the edge, would take the clicks
    m_toolMgr->RunAction( ACTIONS::selectionClear );

    SCOPED_SET_RESET<MODE> scopedDrawMode( m_mode, MODE::ADJUST_SHAPE );

    PATH_CLIENT                         client;
    POLYGON_GEOM_MANAGER                path( client );
    PCB_GRID_HELPER                     grid( m_toolMgr, m_frame->GetMagneticItemsSettings() );
    KIGFX::PREVIEW::POLYGON_ITEM        preview;
    std::optional<ADJUST_SHAPE::CONTOUR> contour;    // the edge being changed, once started
    bool                                reselect = true;
    bool                                refused = false;    // a refusal is on the infobar

    preview.SetStrokeColor( COLOR4D::WHITE );
    preview.SetFillColor( color.WithAlpha( 0.2 ) );
    m_view->Add( &preview );
    m_view->SetVisible( &preview, false );

    m_frame->PushTool( aEvent );

    auto clearRefusal =
            [&]()
            {
                if( refused )
                    m_frame->GetInfoBar()->Dismiss();

                refused = false;
            };

    auto cleanup =
            [&]()
            {
                clearRefusal();
                path.Reset();
                contour.reset();
                grid.ClearSkipPoint();
                grid.FullReset();
                m_view->SetVisible( &preview, false );
                m_controls->SetAutoPan( false );
                m_controls->CaptureCursor( false );
            };

    Activate();
    // Must be done after Activate() so that it gets set into the correct context
    m_controls->ShowCursor( true );
    m_controls->ForceCursorPosition( false );
    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::PENCIL );

    while( TOOL_EVENT* evt = Wait() )
    {
        m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::PENCIL );

        const bool  snapToEdge = !evt->Modifier( MD_SHIFT );
        LEADER_MODE angleSnap = evt->Modifier( MD_CTRL ) ? LEADER_MODE::DIRECT : GetAngleSnapMode();

        grid.SetSnap( snapToEdge );
        grid.SetUseGrid( m_view->GetGAL()->GetGridSnapping() && !evt->DisableGridSnapping() );

        const VECTOR2I mousePos = evt->HasPosition() ? VECTOR2I( evt->Position() )
                                                     : VECTOR2I( m_controls->GetMousePosition() );
        VECTOR2I       cursorPos = GetClampedCoords(
                grid.BestSnapAnchor( mousePos, layers, GRID_GRAPHICS ), COORDS_PADDING );

        // Before the path starts the cursor stays on the edge.  After that it goes to the edge
        // when it is close to it, and a click there finishes the path.
        std::optional<ADJUST_SHAPE::EDGE_POINT> edge =
                ADJUST_SHAPE::NearestEdgePoint( poly, cursorPos, contour );
        bool onEdge = edge.has_value();

        if( contour && onEdge )
        {
            const VECTOR2I nearest =
                    ADJUST_SHAPE::NearestEdgePoint( poly, mousePos, contour )->m_Pos;

            onEdge = snapToEdge
                     && ( VECTOR2D( nearest ) - VECTOR2D( mousePos ) ).EuclideanNorm()
                                <= m_view->ToWorld( FINISH_DISTANCE_PX );
        }

        if( onEdge )
            cursorPos = edge->m_Pos;

        m_controls->ForceCursorPosition( true, cursorPos );
        path.SetLeaderMode( angleSnap );

        if( evt->IsCancelInteractive() )
        {
            if( contour )
            {
                cleanup();
            }
            else
            {
                m_frame->PopTool( aEvent );

                // We've handled the cancel event.  Don't cancel other tools
                evt->SetPassEvent( false );
                break;
            }
        }
        else if( evt->IsActivate() )
        {
            cleanup();

            if( evt->IsPointEditor() )
                continue;    // it runs in the background

            // Leave the selection to the tool that takes over
            reselect = false;

            // Also for the move tool, which would otherwise restart this one afterwards, on
            // whatever polygon is under the cursor then
            m_frame->PopTool( aEvent );
            break;
        }
        else if( evt->IsClick( BUT_RIGHT ) )
        {
            if( !contour )
                m_toolMgr->VetoContextMenuMouseWarp();

            m_menu->ShowContextMenu( selection() );
        }
        else if( evt->IsClick( BUT_LEFT ) || evt->IsDblClick( BUT_LEFT ) )
        {
            if( !contour )
            {
                if( edge && path.AddPoint( cursorPos ) )
                {
                    contour = edge->m_Contour;
                    m_controls->SetAutoPan( true );
                    m_controls->CaptureCursor( true );
                }
            }
            else if( onEdge && path.PolygonPointCount() == 1
                     && cursorPos == path.GetLockedInPoints().CPoint( 0 ) )
            {
                // The second half of a double-click on the start point
            }
            else if( onEdge )
            {
                path.SetCursorPosition( cursorPos );

                SHAPE_POLY_SET             adjusted( poly );
                const ADJUST_SHAPE::RESULT result = ADJUST_SHAPE::AdjustPolygon(
                        adjusted, *contour,
                        ADJUST_SHAPE::FinishPath( path.GetLockedInPoints(),
                                                  path.GetLeaderLinePoints(), cursorPos ) );

                if( result == ADJUST_SHAPE::RESULT::OK )
                {
                    if( BOARD_ITEM* target = findItem() )
                    {
                        BOARD_COMMIT commit( m_frame );

                        commit.Modify( target );
                        setOutline( target, adjusted );
                        commit.Push( _( "Adjust Shape" ) );
                    }

                    cleanup();
                    m_adjustShapeFinished = wxGetLocalTimeMillis();
                    m_frame->PopTool( aEvent );
                    break;
                }

                // Still on the edge near the start: the path hasn't gone anywhere yet
                if( result == ADJUST_SHAPE::RESULT::NO_CHANGE )
                    continue;

                m_frame->ShowInfoBarError( refusal( result ), true );
                refused = true;
            }
            else
            {
                clearRefusal();
                path.AddPoint( cursorPos );
            }
        }
        else if( contour
                 && ( evt->IsAction( &PCB_ACTIONS::deleteLastPoint )
                      || evt->IsAction( &ACTIONS::doDelete )
                      || evt->IsAction( &ACTIONS::undo ) ) )
        {
            clearRefusal();
            grid.FullReset();

            std::optional<VECTOR2I> last = path.DeleteLastCorner();

            if( last && path.IsPolygonInProgress() )
            {
                cursorPos = *last;
                m_controls->WarpMouseCursor( cursorPos, true );
                m_controls->ForceCursorPosition( true, cursorPos );
                path.SetCursorPosition( cursorPos );
                onEdge = false;
            }
            else
            {
                cleanup();
            }
        }
        else if( contour
                 && ( ZONE_FILLER_TOOL::IsZoneFillAction( evt )
                      || evt->IsAction( &ACTIONS::redo ) ) )
        {
            wxBell();
        }
        else if( evt->IsAction( &ACTIONS::undo ) || evt->IsAction( &ACTIONS::redo )
                 || evt->IsAction( &ACTIONS::doDelete ) )
        {
            // The outline the tool started from is about to be out of date
            reselect = false;
            m_frame->PopTool( aEvent );
            evt->SetPassEvent();
            break;
        }
        else if( contour && ( evt->IsMotion() || evt->IsDrag( BUT_LEFT ) ) )
        {
            path.SetCursorPosition( cursorPos );
        }
        else
        {
            evt->SetPassEvent();
        }

        if( contour )
        {
            SHAPE_POLY_SET adjusted( poly );

            // On the edge, show what a click would make
            if( onEdge
                && ADJUST_SHAPE::AdjustPolygon(
                           adjusted, *contour,
                           ADJUST_SHAPE::FinishPath( path.GetLockedInPoints(),
                                                     path.GetLeaderLinePoints(), cursorPos ) )
                           == ADJUST_SHAPE::RESULT::OK )
            {
                const SHAPE_LINE_CHAIN& changed =
                        contour->m_Hole < 0 ? adjusted.COutline( contour->m_Outline )
                                            : adjusted.CHole( contour->m_Outline, contour->m_Hole );

                preview.SetPoints( previewLine( changed ), SHAPE_LINE_CHAIN(), SHAPE_LINE_CHAIN() );
            }
            else
            {
                preview.SetPoints( path.GetLockedInPoints(), path.GetLeaderLinePoints(),
                                   SHAPE_LINE_CHAIN() );
            }

            m_view->SetVisible( &preview, true );
            m_view->Update( &preview, KIGFX::GEOMETRY );
        }
    }

    m_view->Remove( &preview );
    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::ARROW );
    m_controls->ForceCursorPosition( false );
    m_controls->SetAutoPan( false );
    m_controls->CaptureCursor( false );

    if( reselect )
    {
        if( BOARD_ITEM* target = findItem() )
        {
            m_toolMgr->RunAction<EDA_ITEM*>( ACTIONS::selectItem, target );
            m_toolMgr->ProcessEvent( EVENTS::SelectedItemsModified );
        }
    }

    return 0;
}
