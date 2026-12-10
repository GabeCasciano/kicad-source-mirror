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

#ifndef PCBNEW_XSIGNALS_NET_CHAINS_H
#define PCBNEW_XSIGNALS_NET_CHAINS_H

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include <wx/string.h>

#include <kiid.h>

class BOARD;
class FOOTPRINT;
class NETINFO_ITEM;
class PAD;
struct NET_CHAIN_TOTALS_CACHE;   // net_chain_totals.cpp


/**
 * kicad-custom xSignals: one series part (or one element of an isolated resistor array)
 * joining two nets of a chain.
 */
struct NET_CHAIN_BRIDGE
{
    const FOOTPRINT* footprint = nullptr;
    const PAD*       padA = nullptr;     ///< the pad nearer end A (once ends are known)
    const PAD*       padB = nullptr;

    /// Pad-centre distance, IU.
    int64_t Length() const;
};


/**
 * A chain of nets joined by series parts.  Built by NET_CHAIN_BUILDER (pcbnew-side, from the
 * project's xSignals setting); owned by BOARD.  Pointers stay valid until the next rebuild.
 */
struct NET_CHAIN
{
    wxString                      name;
    std::vector<NETINFO_ITEM*>    members;        ///< end-A side first
    std::vector<NET_CHAIN_BRIDGE> bridges;        ///< same order; padA nearer end A
    std::vector<const FOOTPRINT*> parallelParts;  ///< further parts across an already-bridged net pair
    KIID                          terminalA = niluuid;   ///< niluuid = not determined
    KIID                          terminalB = niluuid;
    wxString                      coupledChain;   ///< the P/N partner chain, if any
    std::vector<wxString>         notes;          ///< shown on the xSignals page

    bool HasMember( int aNetCode ) const;
};


/**
 * The board's chains (derived state; rebuilt, never undone).
 */
class NET_CHAINS
{
public:
    const std::vector<NET_CHAIN>& All() const { return m_chains; }

    const NET_CHAIN* Find( const wxString& aName ) const;
    const NET_CHAIN* ForNet( int aNetCode ) const;
    const NET_CHAIN* Coupled( const NET_CHAIN& aChain ) const;

    /// Notes that belong to no chain (e.g. a malformed resistor array).
    const std::vector<wxString>& Notes() const { return m_notes; }

    uint64_t Generation() const { return m_generation; }
    void     SetGeneration( uint64_t aGeneration ) { m_generation = aGeneration; }

    bool Empty() const { return m_chains.empty(); }

    /**
     * Write the chains into the board's nets: members get SetNetChain( name ) and both
     * terminal pads (SetTerminal( 0/1 )); every other net is cleared.
     */
    void ApplyTo( BOARD& aBoard ) const;

    // Builder access.
    std::vector<NET_CHAIN>& Mutable() { return m_chains; }
    std::vector<wxString>&  MutableNotes() { return m_notes; }

    /// Rebuild the name and net indexes after m_chains changed.
    void Reindex();

    /**
     * The chains' totals are measured once per board state and kept here by
     * ComputeNetChainTotals(), so a rebuild drops them.  BOARD calls InvalidateTotals() when it
     * announces changed items; a bumped board time stamp (commit, undo, DRC) invalidates too.
     */
    void     InvalidateTotals() { ++m_totalsEpoch; }
    uint64_t TotalsEpoch() const { return m_totalsEpoch; }

    std::shared_ptr<NET_CHAIN_TOTALS_CACHE>& TotalsCache() const { return m_totalsCache; }

private:
    std::vector<NET_CHAIN>   m_chains;
    std::vector<wxString>    m_notes;
    std::map<int, size_t>    m_byNet;
    std::map<wxString, size_t> m_byName;
    uint64_t                 m_generation = 0;
    uint64_t                 m_totalsEpoch = 0;

    mutable std::shared_ptr<NET_CHAIN_TOTALS_CACHE> m_totalsCache;
};


/**
 * kicad-custom xSignals: true when the board's project has xSignals on (Auto or Only marked).
 * Off (every project by default) the editor is stock KiCad 10's: no chain UI, nothing written.
 */
bool XSignalsOn( const BOARD& aBoard );

#endif // PCBNEW_XSIGNALS_NET_CHAINS_H
