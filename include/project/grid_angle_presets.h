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

#ifndef GRID_ANGLE_PRESETS_H
#define GRID_ANGLE_PRESETS_H

// kicad-custom Grid Angle panel: the grid angles saved per board, in the .kicad_pro under
// "rotated_grid.presets", each with the grid origin it was saved with.

#include <optional>
#include <vector>

#include <json_common.h>
#include <kicommon.h>
#include <math/vector2d.h>
#include <wx/string.h>


/// One saved grid frame: a name, an angle and a grid origin.
struct KICOMMON_API GRID_ANGLE_PRESET
{
    wxString m_Name;
    double   m_AngleDeg = 0.0;   ///< counter-clockwise, normalised to (-180, 180]
    VECTOR2I m_Origin;           ///< grid origin, board units (nm)
};


/// @return @a aDeg in (-180, 180]; 0 for a non-finite angle.
KICOMMON_API double NormalizeGridAngleDeg( double aDeg );

/// @return the normalised angle as "21°", "-21.5°".
KICOMMON_API wxString FormatGridAngle( double aDeg );

/// Read an angle as the Grid Angle dialog does: "°" ignored, trimmed, C or locale number,
/// finite, at most 3600 either way.
KICOMMON_API std::optional<double> ParseGridAngle( const wxString& aText );

/// @return the presets as a JSON array (origins in mm); [] when there are none.
KICOMMON_API nlohmann::json GridAnglePresetsToJson( const std::vector<GRID_ANGLE_PRESET>& aPresets );

/// Read a JSON array of presets, skipping malformed entries.  An entry without a usable name is
/// named after its angle.
KICOMMON_API std::vector<GRID_ANGLE_PRESET> GridAnglePresetsFromJson( const nlohmann::json& aJson );

#endif // GRID_ANGLE_PRESETS_H
