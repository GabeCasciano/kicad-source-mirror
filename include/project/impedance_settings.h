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


#ifndef PROJECT_IMPEDANCE_SETTINGS_H
#define PROJECT_IMPEDANCE_SETTINGS_H

#include <map>
#include <optional>
#include <set>
#include <vector>

#include <wx/string.h>

#include <json_common.h>
#include <kicommon.h>


/**
 * kicad-custom's impedance profile data, stored in the .kicad_pro under its own top-level key
 * "kicad_custom_impedance".  The profiles themselves stay KiCad's TUNING_PROFILEs; this is only
 * what KiCad has no place for.  A profile with an entry here is "managed" by the Impedance panel.
 */

/// The fabricator's process allowances, nm (defaults: JLCPCB's impedance calculator)
struct IMPEDANCE_FAB_ALLOWANCES
{
    int EtchReduction = 12700;     ///< trace top narrower than its base (0.5 mil)
    int MaskOverTrace = 15240;     ///< solder mask on the trace (0.6 mil)
    int MaskBetweenTraces = 25400; ///< solder mask between the traces of a pair (1.0 mil)

    bool operator==( const IMPEDANCE_FAB_ALLOWANCES& ) const = default;
};


/// One layer row of a managed profile
struct IMPEDANCE_ROW_DATA
{
    wxString           Layer;               ///< canonical copper layer name ("In2.Cu")
    bool               WidthLocked = false; ///< the user typed the width: recompute keeps it
    bool               GapLocked = false;   ///< the user typed the gap: recompute keeps it
    std::optional<int> LastWidth;           ///< nm, the width the last recompute wrote
    std::optional<int> LastGap;             ///< nm, the gap the last recompute wrote

    bool operator==( const IMPEDANCE_ROW_DATA& ) const = default;
};


struct KICOMMON_API IMPEDANCE_PROFILE_DATA
{
    wxString                        Name;
    bool                            Auto = true;          ///< recompute from the stackup
    double                          TolerancePct = 10.0;
    wxString                        StackupFingerprint;   ///< of the stackup last computed from
    std::vector<IMPEDANCE_ROW_DATA> Rows;

    IMPEDANCE_ROW_DATA*       FindRow( const wxString& aLayer );
    const IMPEDANCE_ROW_DATA* FindRow( const wxString& aLayer ) const;
    IMPEDANCE_ROW_DATA&       EnsureRow( const wxString& aLayer );

    bool operator==( const IMPEDANCE_PROFILE_DATA& ) const = default;
};


class KICOMMON_API IMPEDANCE_PROJECT_DATA
{
public:
    static constexpr int    VERSION = 1;
    static constexpr double MIN_TOLERANCE_PCT = 0.1;
    static constexpr double MAX_TOLERANCE_PCT = 50.0;

    IMPEDANCE_FAB_ALLOWANCES            Fab;
    std::vector<IMPEDANCE_PROFILE_DATA> Profiles;

    /// No profiles and the fab allowances at their defaults
    bool IsEmpty() const;

    IMPEDANCE_PROFILE_DATA*       Find( const wxString& aName );
    const IMPEDANCE_PROFILE_DATA* Find( const wxString& aName ) const;
    IMPEDANCE_PROFILE_DATA&       Ensure( const wxString& aName, bool aAuto );

    /// Entries follow profile renames (old name → new name)
    void RenameProfiles( const std::map<wxString, wxString>& aOldToNew );

    /// Drop the entries of profiles that no longer exist
    void PruneProfiles( const std::set<wxString>& aExisting );

    /// The section's JSON; null (the key is left out of the file) iff IsEmpty() and the file
    /// didn't have the section
    nlohmann::json ToJson() const;

    /// Tolerant of bad input: wrong types or missing keys give defaults
    static IMPEDANCE_PROJECT_DATA FromJson( const nlohmann::json& aJson );

private:
    bool m_presentInFile = false;
};


/// Add aNew to the accumulated renames aAll, collapsing chains (a→b, b→c gives a→c) and
/// dropping renames back to the original name
KICOMMON_API void MergeProfileRenames( std::map<wxString, wxString>&       aAll,
                                       const std::map<wxString, wxString>& aNew );

#endif // PROJECT_IMPEDANCE_SETTINGS_H
