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
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef PCBNEW_IMPEDANCE_IMPEDANCE_SELECTION_H
#define PCBNEW_IMPEDANCE_IMPEDANCE_SELECTION_H

#include <optional>
#include <vector>

#include <wx/string.h>

#include <impedance/board_impedance.h>

class PCB_TRACK;


/// kicad-custom impedance profiles: selected tracks of one net (or diff pair), layer, width and gap
struct IMPEDANCE_SELECTION_GROUP
{
    wxString           Nets;                  ///< "SIG50", or "USB_D+ / USB_D-" (P first)
    PCB_LAYER_ID       Layer = UNDEFINED_LAYER;
    int                Width = 0;             ///< nm
    std::optional<int> Gap;                   ///< nm, the coupled gap (pairs only)
    int                TrackCount = 0;
    wxString           Profile;               ///< the netclass's tuning profile; empty: none
    bool               Differential = false;  ///< a differential profile (no profile: a pair net)
    bool               Uncoupled = false;     ///< differential, but no partner segment alongside
    double             Target = 0.0;          ///< Ω: Z0, or Zdiff for a differential profile
    double             TolerancePct = 10.0;   ///< from the panel's data (unmanaged: 10)
    IMPEDANCE_KEY      Key;                   ///< what to analyse
};


/**
 * Group tracks (and arcs) by (net or diff pair, layer, width, coupled gap), ordered by the nets'
 * text, then the copper order of the layer, then the width.  Other items are skipped.
 * Caller's thread: it reads the board (connectivity) for the coupled gaps.
 */
std::vector<IMPEDANCE_SELECTION_GROUP> GroupSelectedTracks( const BOARD_IMPEDANCE&              aImpedance,
                                                            const std::vector<const PCB_TRACK*>& aTracks );

#endif // PCBNEW_IMPEDANCE_IMPEDANCE_SELECTION_H
