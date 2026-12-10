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

#ifndef GRID_ANGLE_PANEL_MODEL_H
#define GRID_ANGLE_PANEL_MODEL_H

#include <functional>
#include <vector>

#include <project/grid_angle_presets.h>


/**
 * kicad-custom Grid Angle panel: the list the panel shows, without windows.
 *
 * Row 0 is the built-in "Board axes" (0°, origin (0, 0)), never saved, renamed or deleted;
 * row n >= 1 is saved entry n - 1.  The entries are the project file's, reached through a
 * function so the model follows a project switch.
 */
class GRID_ANGLE_PANEL_MODEL
{
public:
    explicit GRID_ANGLE_PANEL_MODEL( std::function<std::vector<GRID_ANGLE_PRESET>&()> aPresets );

    /// 1 (Board axes) + the saved entries.
    int RowCount() const;

    /// @return the row; row 0 is the Board axes, an out-of-range row is too.
    GRID_ANGLE_PRESET Row( int aRow ) const;

    static bool IsBuiltIn( int aRow ) { return aRow == 0; }

    /// Save the current angle and origin, named after the angle.  Adds nothing when a row
    /// already matches.  @return the matching row or the new entry's row.
    int SaveCurrent( double aAngleDeg, const VECTOR2I& aOrigin );

    /// Rename a saved entry (name trimmed).  @return false for row 0, a bad row or a blank name.
    bool Rename( int aRow, const wxString& aName );

    /// Delete a saved entry.  @return false for row 0 or a bad row.
    bool Delete( int aRow );

    /// @return true when the row holds this frame (angles normalised, within 1e-6°; origins
    /// equal); false for a bad row.
    bool RowMatches( int aRow, double aAngleDeg, const VECTOR2I& aOrigin ) const;

    /// @return the first row with this frame (angles normalised, within 1e-6°; origins equal),
    /// or -1.
    int MatchRow( double aAngleDeg, const VECTOR2I& aOrigin ) const;

private:
    bool isSavedRow( int aRow ) const { return aRow >= 1 && aRow < RowCount(); }

    std::function<std::vector<GRID_ANGLE_PRESET>&()> m_presets;
};

#endif // GRID_ANGLE_PANEL_MODEL_H
