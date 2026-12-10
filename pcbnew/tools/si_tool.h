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

#ifndef PCBNEW_TOOLS_SI_TOOL_H
#define PCBNEW_TOOLS_SI_TOOL_H

#include <tools/pcb_tool_base.h>


/**
 * kicad-custom SI reflection analysis: Inspect ▸ Reflection Analysis… opens (or raises) the one
 * modeless reflection dialog on the selected net, else the highlighted one.
 */
class SI_TOOL : public PCB_TOOL_BASE
{
public:
    SI_TOOL();

    /// Closes the dialog when the board is replaced
    void Reset( RESET_REASON aReason ) override;

    int ShowReflectionAnalysis( const TOOL_EVENT& aEvent );

    /// The net to start on: the first selected connected item's, else the highlighted one
    wxString InitialNet() const;

private:
    void setTransitions() override;
};

#endif // PCBNEW_TOOLS_SI_TOOL_H
