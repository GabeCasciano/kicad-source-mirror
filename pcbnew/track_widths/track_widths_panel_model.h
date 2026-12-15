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
 * @file track_widths_panel_model.h
 * kicad-custom Track Widths panel: which nets the panel shows, and the text of its tables.
 */

#ifndef PCBNEW_TRACK_WIDTHS_TRACK_WIDTHS_PANEL_MODEL_H
#define PCBNEW_TRACK_WIDTHS_TRACK_WIDTHS_PANEL_MODEL_H

#include <cstddef>
#include <functional>
#include <set>
#include <vector>

#include <track_widths/net_track_widths.h>

class BOARD;


/// The panel shows at most this many nets.
static constexpr size_t TRACK_WIDTHS_MAX_NETS = 8;


/**
 * The nets the panel shows: the highlighted nets (> 0, ascending) when the highlight is on and
 * there are any; otherwise the net of the selection, if the selected items carry exactly one
 * net (> 0); otherwise none.
 */
std::vector<int> TrackWidthsPanelNets( bool aHighlightOn, const std::set<int>& aHighlighted,
                                       const std::set<int>& aSelectionNets );


/// One net with its per-layer width rules.
struct TRACK_WIDTHS_NET
{
    wxString                     m_NetName;    ///< unescaped
    wxString                     m_NetClass;   ///< human-readable net class name
    std::vector<NET_LAYER_WIDTH> m_Rows;
};


/// The first TRACK_WIDTHS_MAX_NETS of aNetCodes that are on the board and have rows.
std::vector<TRACK_WIDTHS_NET> CollectTrackWidthsNets( const BOARD* aBoard,
                                                      const std::vector<int>& aNetCodes );


/// One layer's line of a table, as text.
struct TRACK_WIDTHS_ROW
{
    wxString m_Layer;
    wxString m_Recommended;
    wxString m_Min;
    wxString m_Max;
    wxString m_Source;
    bool     m_Active = false;   ///< the editor's active layer
};


/// One table: one net, or several nets whose rows are identical.
struct TRACK_WIDTHS_SECTION
{
    wxString                      m_Nets;      ///< net names joined with ", "
    wxString                      m_NetClass;  ///< distinct net classes joined with ", "
    std::vector<TRACK_WIDTHS_ROW> m_Rows;
};


/// Everything the panel shows.
struct TRACK_WIDTHS_VIEW
{
    std::vector<TRACK_WIDTHS_SECTION> m_Sections;
    int                               m_MoreNets = 0;   ///< nets left out by the cap
};


/**
 * Lay out aNets as tables.  Nets with identical rows share a section (in first-appearance
 * order); a missing min, opt or max reads "—"; the row of aActiveLayer is marked active.
 *
 * @param aTotalNets how many nets there were before CollectTrackWidthsNets capped them.
 */
TRACK_WIDTHS_VIEW BuildTrackWidthsView( const std::vector<TRACK_WIDTHS_NET>& aNets,
                                        size_t aTotalNets, PCB_LAYER_ID aActiveLayer,
                                        const std::function<wxString( PCB_LAYER_ID )>& aLayerName,
                                        const std::function<wxString( int )>& aFormat );

#endif // PCBNEW_TRACK_WIDTHS_TRACK_WIDTHS_PANEL_MODEL_H
