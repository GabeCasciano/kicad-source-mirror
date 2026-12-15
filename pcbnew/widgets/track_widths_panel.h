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

class HTML_WINDOW;
class PCB_EDIT_FRAME;
class wxCommandEvent;
class wxShowEvent;


/**
 * A read-only pane: for the highlighted nets (or, with no highlight, the selection's net) a
 * table per net of the track width rule on each copper layer, the active layer marked.
 *
 * Nothing is evaluated while the pane is hidden; it catches up when shown.
 */
class TRACK_WIDTHS_PANEL : public wxPanel, public BOARD_LISTENER
{
public:
    TRACK_WIDTHS_PANEL( wxWindow* aParent, PCB_EDIT_FRAME* aFrame );
    ~TRACK_WIDTHS_PANEL() override;

    /// The frame has a new board: listen to it and show its nets.
    void OnBoardChanged();

    /// Re-read which nets to show and re-evaluate their rules (rules or net classes changed).
    void Recompute();

    /// The highlight or the selection may have changed: recompute only if the nets differ.
    void OnNetsMayHaveChanged();

    /// Redraw from the last evaluation (active layer or units changed); evaluates no rules.
    void Redisplay();

    // BOARD_LISTENER
    void OnBoardHighlightNetChanged( BOARD& aBoard ) override;
    void OnBoardNetSettingsChanged( BOARD& aBoard ) override;

private:
    std::vector<int> currentNets() const;
    wxString         renderHtml( const TRACK_WIDTHS_VIEW& aView ) const;

    void onUnitsChanged( wxCommandEvent& aEvent );
    void onShow( wxShowEvent& aEvent );

    PCB_EDIT_FRAME* m_frame;
    BOARD*          m_board = nullptr;
    HTML_WINDOW*    m_html;

    std::vector<int>              m_netCodes;    ///< the nets last evaluated
    std::vector<TRACK_WIDTHS_NET> m_nets;        ///< their rules (at most TRACK_WIDTHS_MAX_NETS)
    bool                          m_stale = true;
};

#endif // PCBNEW_WIDGETS_TRACK_WIDTHS_PANEL_H
