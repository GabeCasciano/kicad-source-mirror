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

#ifndef PCBNEW_XSIGNALS_NET_CHAIN_BUILDER_H
#define PCBNEW_XSIGNALS_NET_CHAIN_BUILDER_H

#include <utility>
#include <vector>

#include <wx/string.h>

#include <project/xsignals_settings.h>
#include <xsignals/net_chains.h>

class BOARD;
class FOOTPRINT;
class PAD;


/// Footprint field that overrides the mode for one part: "force", "block" or "array" (any case).
inline const wxString XSIGNALS_FIELD = wxS( "xSignal" );

/// Component class that marks a series part in "Only marked parts" mode.
inline const wxString XSIGNALS_COMPONENT_CLASS = wxS( "xSignal" );


/**
 * kicad-custom xSignals: build the board's chains from its series parts (pcbnew side; nothing
 * is read from or written to the board file).
 *
 * A footprint bridges its two nets when it has exactly two pads with a net, on different nets,
 * is not DNP and not a net tie, and then:
 *   - field xSignal=block → never; xSignal=force → always (skips the power and diff-pair checks);
 *   - otherwise neither net is a power net, the nets are not a diff pair, and the mode is AUTO,
 *     or MARKED and the part has component class xSignal.
 * Mode OFF builds nothing at all.  Isolated resistor arrays (field xSignal=array, or a
 * R_Array_Convex_/R_Array_Concave_ footprint) bridge pad n ↔ pad 2N+1−n per element under the
 * same rule.
 */
class NET_CHAIN_BUILDER
{
public:
    static NET_CHAINS Build( BOARD& aBoard, const XSIGNALS_SETTINGS& aSettings );

    /// A pad with pin type power_in/power_out, or a copper zone (not a rule area), on the net.
    static bool IsPowerNet( const BOARD& aBoard, int aNetCode );

    /// The 2-pad rule for one footprint.
    static bool IsBridge( BOARD& aBoard, const FOOTPRINT& aFootprint, XSIGNALS_MODE aMode );

    /**
     * The elements (pad n, pad 2N+1−n) of an isolated resistor array; empty when the footprint
     * is not one.  @a aNote receives the reason when xSignal=array is set on a part that cannot
     * be an array.
     */
    static std::vector<std::pair<const PAD*, const PAD*>> ArrayElements( const FOOTPRINT& aFootprint,
                                                                       wxString* aNote );
};

#endif // PCBNEW_XSIGNALS_NET_CHAIN_BUILDER_H
