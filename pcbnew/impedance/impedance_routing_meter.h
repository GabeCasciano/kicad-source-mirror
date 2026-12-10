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

#ifndef PCBNEW_IMPEDANCE_IMPEDANCE_ROUTING_METER_H
#define PCBNEW_IMPEDANCE_IMPEDANCE_ROUTING_METER_H

#include <optional>
#include <vector>

#include <wx/string.h>

#include <impedance/board_impedance.h>
#include <impedance/impedance_meter.h>

class IMPEDANCE_CACHE;
class NETINFO_ITEM;
class NETCLASS;


/// What the router is placing
struct IMPEDANCE_ROUTING_STATE
{
    std::vector<const NETINFO_ITEM*> Nets;           ///< the routed net(s); a pair: P and N
    PCB_LAYER_ID                     Layer = UNDEFINED_LAYER;
    int                              Width = 0;      ///< nm
    int                              Gap = 0;        ///< nm (diff pair)
    bool                             DiffPair = false;
};


/// What the meter next to the cursor shows
struct IMPEDANCE_ROUTING_DISPLAY
{
    bool                                 Visible = false;
    wxString                             Title;        ///< "SE50 · F.Cu"
    wxString                             ValueText;    ///< "50.1 Ω", or "…" while computing
    wxString                             TargetText;   ///< "50 Ω ± 10%"
    std::optional<IMPEDANCE_METER_STATE> Meter;        ///< once the value is known
};


/**
 * kicad-custom impedance profiles: the live meter's logic.  Shown only for a net whose netclass
 * links a managed profile with a target, in the matching mode (a differential profile in
 * diff-pair mode, a single-ended one otherwise).  Values come from the shared cache, so moving the
 * cursor never blocks on an analysis.
 */
class IMPEDANCE_ROUTING_METER
{
public:
    explicit IMPEDANCE_ROUTING_METER( IMPEDANCE_CACHE& aCache );

    IMPEDANCE_ROUTING_DISPLAY Update( const BOARD_IMPEDANCE& aImpedance, const IMPEDANCE_ROUTING_STATE& aState,
                                      bool aEnabled );

    /// Queue the analysis of every row (layer, width, gap) of the routed net's profile
    void Prewarm( const BOARD_IMPEDANCE& aImpedance, const IMPEDANCE_ROUTING_STATE& aState );

private:
    /// The routed net's profile when the meter applies to it, else nullptr
    const TUNING_PROFILE* profileFor( const BOARD_IMPEDANCE& aImpedance, const IMPEDANCE_ROUTING_STATE& aState,
                                      const NETCLASS** aNetclass ) const;

    IMPEDANCE_CACHE& m_cache;
};

#endif // PCBNEW_IMPEDANCE_IMPEDANCE_ROUTING_METER_H
