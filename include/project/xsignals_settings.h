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

#ifndef XSIGNALS_SETTINGS_H
#define XSIGNALS_SETTINGS_H

#include <map>
#include <utility>

#include <wx/string.h>

#include <json_common.h>
#include <kicommon.h>


/**
 * kicad-custom xSignals: where chains of nets through series parts come from.
 *
 *  - OFF:    no chains (stock KiCad; the default for every project).
 *  - AUTO:   every eligible 2-pad part (and isolated resistor array element) bridges its nets.
 *  - MARKED: only parts with component class "xSignal" (or field xSignal=force) bridge.
 */
enum class XSIGNALS_MODE
{
    OFF,
    AUTO,
    MARKED
};


/**
 * Per-project xSignals settings, stored under the top-level ".kicad_pro" key
 * "kicad_custom_xsignals" (stock KiCad keeps unknown top-level keys untouched).
 *
 * Format (version 1):
 *   { "version": 1, "mode": "off"|"auto"|"marked",
 *     "chain_names": { "<member net full name>": "<chain name>" },
 *     "terminals":   { "<chain name>": [ "U1.3", "U2.7" ] } }
 *
 * A newer version is kept verbatim and treated as mode OFF (read-only).
 */
struct KICOMMON_API XSIGNALS_SETTINGS
{
    static constexpr int VERSION = 1;

    XSIGNALS_MODE                                     m_Mode = XSIGNALS_MODE::OFF;
    std::map<wxString, wxString>                      m_ChainNames;   ///< member net full name → chain name
    std::map<wxString, std::pair<wxString, wxString>> m_Terminals;    ///< chain name → ( "U1.3", "U2.7" )

    /// True when the loaded settings come from a newer format; they are then kept verbatim.
    bool IsReadOnly() const { return m_readOnly; }

    /// {} when off and without overrides; the loaded JSON verbatim when read-only.
    nlohmann::json ToJson() const;

    /// Unknown mode → OFF; malformed entries skipped; never throws.
    void FromJson( const nlohmann::json& aJson );

    static wxString      ModeToString( XSIGNALS_MODE aMode );
    static XSIGNALS_MODE ModeFromString( const wxString& aMode );

    bool operator==( const XSIGNALS_SETTINGS& aOther ) const;

private:
    bool           m_readOnly = false;
    nlohmann::json m_verbatim;
};

#endif // XSIGNALS_SETTINGS_H
