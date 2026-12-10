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

/**
 * @file pdn_settings.h
 * kicad-custom PDN IR drop: the analyses saved with the project (top-level .kicad_pro key
 * "kicad_custom_pdn", versioned).  Common-library data only: no pcbnew types.
 */

#ifndef PDN_SETTINGS_H
#define PDN_SETTINGS_H

#include <optional>
#include <vector>

#include <wx/string.h>

#include <json_common.h>
#include <kicommon.h>


/// A source or sink: a footprint (by UUID, the reference as a fallback) and some of its pads.
struct KICOMMON_API PDN_PART_SETTINGS
{
    wxString              m_Ref;
    wxString              m_Uuid;
    std::vector<wxString> m_Pads;        ///< empty = all of the part's pads on the net
    double                m_Value = 0.0; ///< volts (source) or amps (sink)
    std::optional<double> m_MinVolts;    ///< sinks only; written only when set

    bool operator==( const PDN_PART_SETTINGS& aOther ) const = default;
};


struct KICOMMON_API PDN_ANALYSIS_SETTINGS
{
    wxString                       m_Name;
    wxString                       m_Net;
    wxString                       m_ReturnNet;              ///< empty = ideal return
    double                         m_TemperatureC = 20.0;
    double                         m_ResistivityOhmM = 1.72e-8;   ///< at 20 C
    double                         m_PlatingMm = 0.0;        ///< 0 = the board's default
    double                         m_MeshMaxEdgeMm = 0.5;
    std::vector<PDN_PART_SETTINGS> m_Sources;
    std::vector<PDN_PART_SETTINGS> m_Sinks;

    bool operator==( const PDN_ANALYSIS_SETTINGS& aOther ) const = default;
};


class KICOMMON_API PDN_SETTINGS
{
public:
    static constexpr int VERSION = 1;

    std::vector<PDN_ANALYSIS_SETTINGS> m_Analyses;

    /// {} when there are no analyses; the loaded JSON verbatim when read-only.
    nlohmann::json ToJson() const;

    /// Absent fields take their defaults; malformed entries are skipped; never throws.
    void FromJson( const nlohmann::json& aJson );

    /// True when the loaded setup comes from a newer format; it is then kept verbatim.
    bool IsReadOnly() const { return m_readOnly; }

private:
    bool           m_readOnly = false;
    nlohmann::json m_verbatim;
};

#endif // PDN_SETTINGS_H
