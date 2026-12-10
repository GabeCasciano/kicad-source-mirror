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
 * kicad-custom SI reflection analysis: an SI_CIRCUIT as an ngspice netlist.  Built-in elements
 * only (Y = TXL, R, L, C, V, E, F and subcircuits; a coupled pair is written as its even and
 * odd modes); numbers are written with fmt "{:.9g}", independent of the locale.
 */

#ifndef COMMON_SI_SI_NETLIST_WRITER_H
#define COMMON_SI_SI_NETLIST_WRITER_H

#include <string>
#include <vector>

#include <si/si_circuit.h>


/**
 * The netlist for ngspice.  @a aStandalone adds a `.print tran` of the probes, so that
 * `ngspice -b` simulates an exported file on its own.
 */
std::string SiWriteNetlist( const SI_CIRCUIT& aCircuit, bool aStandalone = false );

/// "v(<node>)" for each probe, in order
std::vector<std::string> SiProbeVectors( const SI_CIRCUIT& aCircuit );

#endif // COMMON_SI_SI_NETLIST_WRITER_H
