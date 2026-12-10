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
 * kicad-custom SI reflection analysis: the circuit simulated for a net, independent of the board
 * and of ngspice.  Node 0 is ground; other nodes are added by name.  SI units throughout.
 */

#ifndef COMMON_SI_SI_CIRCUIT_H
#define COMMON_SI_SI_CIRCUIT_H

#include <set>
#include <string>
#include <vector>

#include <si/si_models.h>


/// A ground-referenced uniform line (ngspice TXL) from node a to node b
struct SI_LINE
{
    int         a, b;
    SI_RLGC     p;
    double      lengthM;
    std::string label;
};

/// An edge-coupled pair: lines a1 → b1 and a2 → b2 (written as its even and odd modes)
struct SI_COUPLED
{
    int         a1, a2, b1, b2;
    SI_MAXWELL  m;
    double      lengthM;
    std::string label;
};

/// A resistor, inductor or capacitor between nodes a and b (0 = ground)
struct SI_LUMPED
{
    enum class KIND
    {
        R,
        L,
        C
    };

    KIND        kind;
    int         a, b;
    double      value;
    std::string label;
};

/// An ideal edge from vFrom to vTo, starting at delay, 10–90 % in tr1090 (a linear ramp of
/// tr1090 / 0.8), behind rs ohms, driving node
struct SI_STEP_SOURCE
{
    int         node;
    double      vFrom, vTo, delay, tr1090, rs;
    std::string label;
};

/// A subcircuit (IBIS model): its definition text and the nodes of one instance
struct SI_SUBCKT
{
    std::string      name, text;
    std::vector<int> nodes;
    std::string      label;
};


class SI_CIRCUIT
{
public:
    SI_CIRCUIT();

    /**
     * A new node (> 0).  The name is sanitised to [A-Za-z0-9_] with runs of '_' collapsed (so the
     * writer's internal "<node>__v" can't collide) and made unique, ignoring case as ngspice
     * does, by a suffix _1, _2, ….
     */
    int AddNode( const std::string& aName );

    /// "0" for ground
    const std::string& NodeName( int aNode ) const;

    int NodeCount() const { return (int) m_names.size(); }

    std::vector<SI_LINE>        lines;
    std::vector<SI_COUPLED>     coupled;
    std::vector<SI_LUMPED>      lumped;
    std::vector<SI_STEP_SOURCE> sources;
    std::vector<SI_SUBCKT>      subckts;
    std::vector<int>            probes;

    double      tStop = 0;
    double      tStep = 0;
    std::string title;

private:
    std::vector<std::string> m_names;   ///< [0] = "0"
    std::set<std::string>    m_taken;   ///< lower case
};


/**
 * Replace every SI_LINE whose delay is below @a aMaxTd by a lumped π: series L (and R when
 * r ≠ 0) from a to b, C / 2 from each end to ground.  SI_COUPLED lines are never lumped.
 */
void SiLumpShortLines( SI_CIRCUIT& aCircuit, double aMaxTd );

#endif // COMMON_SI_SI_CIRCUIT_H
