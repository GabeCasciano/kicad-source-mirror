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
 * @file net_track_widths.h
 * kicad-custom Track Widths panel: the track width rules of a net on each copper layer.
 */

#ifndef PCBNEW_TRACK_WIDTHS_NET_TRACK_WIDTHS_H
#define PCBNEW_TRACK_WIDTHS_NET_TRACK_WIDTHS_H

#include <vector>

#include <core/minoptmax.h>
#include <layer_ids.h>
#include <wx/string.h>

class BOARD;


/// The track width rule that applies to a net on one copper layer.
struct NET_LAYER_WIDTH
{
    PCB_LAYER_ID   m_Layer = UNDEFINED_LAYER;
    MINOPTMAX<int> m_Value;    ///< min / opt ("recommended") / max, each possibly unset
    wxString       m_Source;   ///< the rule's name, as DRC reports it (DRC_CONSTRAINT::GetName)

    /// Same layer, same source, and the same min, opt and max (set or unset).
    bool operator==( const NET_LAYER_WIDTH& aOther ) const;
};


/**
 * The track width rule of a net on every enabled copper layer, in stackup order (front to
 * back).  Each layer is evaluated with DRC_ENGINE::EvalRules( TRACK_WIDTH_CONSTRAINT ) on a
 * temporary track of the net placed outside the board, so rules that depend on a rule area
 * never apply.
 *
 * @return nothing if aBoard is null or has no DRC engine, if aNetCode <= 0 or if the net is
 *         not on the board.
 */
std::vector<NET_LAYER_WIDTH> ComputeNetTrackWidths( const BOARD* aBoard, int aNetCode );

#endif // PCBNEW_TRACK_WIDTHS_NET_TRACK_WIDTHS_H
