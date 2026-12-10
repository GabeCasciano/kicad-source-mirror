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

#ifndef PCBNEW_TOOLS_IMPEDANCE_TOOL_H
#define PCBNEW_TOOLS_IMPEDANCE_TOOL_H

#include <vector>

#include <tools/pcb_tool_base.h>

class PCB_TRACK;
class TOOL_MANAGER;


/**
 * kicad-custom impedance profiles: feeds the Impedance panel the selected tracks, and toggles
 * the panel.
 */
class IMPEDANCE_TOOL : public PCB_TOOL_BASE
{
public:
    IMPEDANCE_TOOL();

    void Reset( RESET_REASON aReason ) override {}

    int UpdateSelection( const TOOL_EVENT& aEvent );
    int TogglePanel( const TOOL_EVENT& aEvent );

    /// The tracks and arcs in the PCB selection
    static std::vector<const PCB_TRACK*> SelectedTracks( TOOL_MANAGER* aToolManager );

private:
    void setTransitions() override;
};

#endif // PCBNEW_TOOLS_IMPEDANCE_TOOL_H
