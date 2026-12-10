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

/**
 * kicad-custom SI reflection analysis: the circuit of a net — lines, coupled lines, vias,
 * endpoints and the stimulus.
 */

#ifndef PCBNEW_SI_SI_CIRCUIT_BUILDER_H
#define PCBNEW_SI_SI_CIRCUIT_BUILDER_H

#include <map>
#include <vector>

#include <wx/string.h>

#include <si/si_circuit.h>
#include <si/si_setup.h>

class BOARD;
class SI_IBIS_PROVIDER;
class SI_LINE_PARAMS_SOURCE;
struct SI_TOPOLOGY;


struct SI_BUILD_RESULT
{
    SI_CIRCUIT              circuit;
    std::map<wxString, int> padNodes;   ///< "U1-4" → circuit node
    wxString                error;      ///< non-empty: no circuit
    std::vector<wxString>   warnings;
};


/**
 * Pads become nodes "<REF>_<PAD>"; edges TXL lines (coupled pairs as even/odd modes); a via a π per pair
 * of consecutive layers it joins plus its stubs' capacitance; drivers step sources, receivers
 * C_in and terminations.  Lines with td < t_r / 10 are lumped.  Fails when a pad isn't
 * connected, there's no driver or no receiver, or a line can't be modelled.
 */
SI_BUILD_RESULT SiBuildCircuit( const BOARD& aBoard, const SI_TOPOLOGY& aTopology, const SI_CHAIN& aChain,
                                const SI_SETUP& aSetup, const SI_LINE_PARAMS_SOURCE& aParams,
                                const SI_IBIS_PROVIDER* aIbis = nullptr );

#endif // PCBNEW_SI_SI_CIRCUIT_BUILDER_H
