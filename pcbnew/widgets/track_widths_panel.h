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
 * @file track_widths_panel.h
 * kicad-custom Track Widths panel: the recommended track width of the highlighted net on every
 * copper layer.
 */

#ifndef PCBNEW_WIDGETS_TRACK_WIDTHS_PANEL_H
#define PCBNEW_WIDGETS_TRACK_WIDTHS_PANEL_H

#include <vector>

#include <board.h>
#include <track_widths/track_widths_panel_model.h>
#include <wx/panel.h>
#include <wx/timer.h>

class HTML_WINDOW;
class PCB_EDIT_FRAME;
class wxCommandEvent;
class wxShowEvent;
class wxTimerEvent;


/**
 * A read-only pane: for the highlighted nets (or, with no highlight, the selection's net) a
 * table per net of the track width rule on each copper layer, the active layer marked.
 *
 * Nothing is evaluated while the pane is hidden; it catches up when shown.  Notifications only
 * start a short one-shot timer, so a burst of them costs one evaluation and the panel never reads
 * the rules (or the highlight) halfway through a change.  The board is always
 * the frame's: a replaced board is deleted before the frame says so, so none is kept here.
 */
class TRACK_WIDTHS_PANEL : public wxPanel, public BOARD_LISTENER
{
public:
    TRACK_WIDTHS_PANEL( wxWindow* aParent, PCB_EDIT_FRAME* aFrame );
    ~TRACK_WIDTHS_PANEL() override;

    /// The frame's board is loaded (its rules are ready): listen to it and show its nets.
    void OnBoardChanged();

    /// Re-read which nets to show and re-evaluate their rules now.  Only call it when the rules
    /// are complete (not from inside DRC_ENGINE::InitEngine); otherwise use ScheduleRecompute.
    void Recompute();

    /// Re-evaluate after the current event (rules, net classes or visibility changed).
    void ScheduleRecompute();

    /// The highlight or the selection may have changed: after the current event, re-evaluate
    /// if the nets to show differ.
    void OnNetsMayHaveChanged();

    /// Redraw from the last evaluation (active layer or units changed); evaluates no rules.
    void Redisplay();

    // BOARD_LISTENER
    void OnBoardHighlightNetChanged( BOARD& aBoard ) override;
    void OnBoardNetSettingsChanged( BOARD& aBoard ) override;

private:
    BOARD*           board() const;
    std::vector<int> currentNets() const;
    wxString         renderHtml( const TRACK_WIDTHS_VIEW& aView ) const;

    /// Update shortly, after the current event; aForce re-evaluates even if the nets to show
    /// are the same
    void requestUpdate( bool aForce );

    void onUnitsChanged( wxCommandEvent& aEvent );
    void onFrameBoardChanged( wxCommandEvent& aEvent );
    void onShow( wxShowEvent& aEvent );
    void onUpdateTimer( wxTimerEvent& aEvent );

    PCB_EDIT_FRAME* m_frame;
    HTML_WINDOW*    m_html;

    std::vector<int>              m_netCodes;    ///< the nets last evaluated
    std::vector<TRACK_WIDTHS_NET> m_nets;        ///< their rules (at most TRACK_WIDTHS_MAX_NETS)
    bool                          m_stale = true;
    wxTimer                       m_updateTimer;   ///< one-shot: coalesces notifications
};

#endif // PCBNEW_WIDGETS_TRACK_WIDTHS_PANEL_H
