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

#ifndef PCBNEW_XSIGNALS_PANEL_MODEL_H
#define PCBNEW_XSIGNALS_PANEL_MODEL_H

#include <optional>

#include <wx/string.h>

#include <project/xsignals_settings.h>
#include <xsignals/net_chain_totals.h>
#include <xsignals/net_chains.h>

class BOARD;


/**
 * kicad-custom xSignals: what the Board Setup ▸ xSignals page edits.  Holds a copy of the
 * project's settings and a preview of the chains they give; the board is never changed.
 */
class XSIGNALS_PANEL_MODEL
{
public:
    XSIGNALS_PANEL_MODEL( BOARD& aBoard, const XSIGNALS_SETTINGS& aSettings );

    /// Chains built from the edited settings.
    const NET_CHAINS& Preview() const { return m_preview; }

    /// Change the mode and rebuild the preview.
    void SetMode( XSIGNALS_MODE aMode );

    /**
     * Name chain @a aChain @a aNewName: stores it against the chain's first member net (sorted)
     * and drops other names stored against its nets.  Rejects an empty name, whitespace or a
     * quote in it, and another chain's name.
     */
    bool Rename( const wxString& aChain, const wxString& aNewName, wxString* aError );

    /// Set the chain's end pads from "U1.3, U2.7" (two existing pads on its nets); "" clears.
    bool SetEnds( const wxString& aChain, const wxString& aText, wxString* aError );

    const XSIGNALS_SETTINGS& Settings() const { return m_settings; }

    /**
     * The total DRC will give @a aChain (a preview chain), or nullopt while the board's chain
     * differs from it (other name, members, ends or bridges): the totals read the board's chains,
     * so a changed chain's total is known after OK.
     */
    std::optional<NET_CHAIN_TOTALS> Totals( const NET_CHAIN& aChain ) const;

private:
    void rebuild();

    BOARD&            m_board;
    XSIGNALS_SETTINGS m_settings;
    NET_CHAINS        m_preview;
};

#endif // PCBNEW_XSIGNALS_PANEL_MODEL_H
