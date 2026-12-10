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

#ifndef PCBNEW_DIALOGS_DIALOG_SI_REFLECTION_H
#define PCBNEW_DIALOGS_DIALOG_SI_REFLECTION_H

#include <dialog_shim.h>

class PCB_EDIT_FRAME;


/**
 * kicad-custom SI reflection analysis: the modeless Reflection Analysis dialog.
 */
class DIALOG_SI_REFLECTION : public DIALOG_SHIM
{
public:
    static const wxString WINDOW_NAME;

    DIALOG_SI_REFLECTION( PCB_EDIT_FRAME* aFrame, const wxString& aNet );

    /// Switch to another net (keeps the pair checkbox)
    void SetNet( const wxString& aNet );

private:
    void onClose( wxCloseEvent& aEvent );

    PCB_EDIT_FRAME* m_frame;
    wxString        m_net;
};

#endif // PCBNEW_DIALOGS_DIALOG_SI_REFLECTION_H
