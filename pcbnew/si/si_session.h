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
 * kicad-custom SI reflection analysis: what the dialog works on — a net (or pair), its chain,
 * topology and setup, the circuit built from them and the measured results.  No wx UI here.
 */

#ifndef PCBNEW_SI_SI_SESSION_H
#define PCBNEW_SI_SI_SESSION_H

#include <vector>

#include <wx/string.h>

#include <si/si_circuit_builder.h>
#include <si/si_setup.h>
#include <si/si_topology.h>
#include <si/si_waveform_metrics.h>

class BOARD;
class PROJECT;
class SI_IBIS_PROVIDER;
class SI_LINE_PARAMS_SOURCE;
struct SI_RUN_RESULT;


/// One plotted wave: a pad (or, in a pair, a part's P − N)
struct SI_PROBE_RESULT
{
    wxString            label;      ///< "R2-1", or "U7 (diff)" in a pair
    bool                isDriver = false;
    std::vector<double> t, v;
    SI_EDGE_METRICS     metrics;
};


class SI_SESSION
{
public:
    SI_SESSION( BOARD& aBoard, PROJECT& aProject );

    /**
     * Work on @a aNet (with @a aDiffPair, the pair it is half of; P comes first): its chain,
     * topology and setup — the saved one, reconciled with the board (pads gone are dropped with a
     * warning, new pads added as receivers), else the default.
     */
    bool SetNet( const wxString& aNet, bool aDiffPair, wxString* aError );

    /**
     * Chain and topology again from the board as it is now (the dialog is modeless, the board
     * may have changed), keeping the setup — reconciled like a saved one.  False, with no chain
     * and no topology, when the net is gone.  The chain and topology hold board pointers: refresh
     * before using them after the board may have changed.
     */
    bool Refresh( wxString* aError );

    SI_SETUP&                    Setup() { return m_setup; }
    const SI_SETUP&              Setup() const { return m_setup; }
    const SI_TOPOLOGY&           Topology() const { return m_topology; }
    const SI_CHAIN&              Chain() const { return m_chain; }
    const std::vector<wxString>& Warnings() const { return m_warnings; }

    /// The footprints of the series parts on the chain, by reference
    std::vector<wxString> SeriesParts() const;

    /// The circuit of the board as it is now: refreshes first
    SI_BUILD_RESULT Build( const SI_LINE_PARAMS_SOURCE& aParams, const SI_IBIS_PROVIDER* aIbis );

    /**
     * The probed waves with their edge metrics: drivers first, then receivers, each in setup order;
     * in a pair one wave per part, P − N.  Uses no board item (the board may change while
     * ngspice runs).
     */
    std::vector<SI_PROBE_RESULT> Analyse( const SI_BUILD_RESULT& aBuild, const SI_RUN_RESULT& aRun ) const;

    /// Store the setup in the project file (in memory); false when its section is from a newer version
    bool SaveSetup();

private:
    /// SetNet with aCurrent null (the saved setup), Refresh with the current one
    bool load( const wxString& aNet, bool aDiffPair, const SI_SETUP* aCurrent, wxString* aError );

    /// A pad of the last build, for Analyse
    struct BUILT_PAD
    {
        wxString name;      ///< "R2-1"
        wxString ref;       ///< "R2"
        bool     pSide;     ///< on the setup net's side of the chain
    };

    BOARD&                m_board;
    PROJECT&              m_project;
    SI_SETUP              m_setup;
    SI_CHAIN              m_chain;
    SI_TOPOLOGY           m_topology;
    std::vector<wxString> m_warnings;
    std::vector<BUILT_PAD> m_builtPads;
};

#endif // PCBNEW_SI_SI_SESSION_H
