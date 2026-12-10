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
 * kicad-custom SI reflection analysis: qa_spice helpers that run SI circuits through libngspice.
 */

#ifndef QA_SPICE_SI_TEST_SIM_H
#define QA_SPICE_SI_TEST_SIM_H

#include <map>
#include <string>
#include <vector>

#include <si/si_circuit.h>


struct SI_TEST_WAVES
{
    std::vector<double>                         t;
    std::map<std::string, std::vector<double>> v;     ///< keyed by node name

    double At( const std::string& aNode, double aT ) const;           ///< linear interpolation
    double Max( const std::string& aNode, double aT0, double aT1 ) const;
    double Min( const std::string& aNode, double aT0, double aT1 ) const;
    double FirstCrossing( const std::string& aNode, double aLevel ) const;   ///< NaN if none

    const std::vector<double>& Wave( const std::string& aNode ) const;
};


/// Write @a aCircuit's netlist and simulate it; probes are its probe nodes
SI_TEST_WAVES SiTestSimulate( const SI_CIRCUIT& aCircuit );

/// Simulate a netlist and read v(<node>) for each of @a aNodes
SI_TEST_WAVES SiTestSimulateText( const std::string& aNetlist, const std::vector<std::string>& aNodes );

/**
 * A 0 → 1 V step (tr 10–90 % = 100 ps, no delay) behind @a aRs into a line of @a aLengthM metres
 * (@a aZ0, @a aTdPerM, lossless) loaded by @a aRl to ground.  Nodes "src" (line input) and "load"
 * (line output), both probed; tStep 5 ps, tStop 8 ns.
 */
SI_CIRCUIT SiTestLineCircuit( double aRs, double aRl, double aLengthM = 0.15, double aZ0 = 50,
                              double aTdPerM = 6.6667e-9 );

#endif // QA_SPICE_SI_TEST_SIM_H
