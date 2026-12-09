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

#ifndef PANEL_SETUP_XSIGNALS_H
#define PANEL_SETUP_XSIGNALS_H

#include <memory>
#include <vector>

#include <wx/panel.h>

#include <project/xsignals_settings.h>

class PCB_EDIT_FRAME;
class WX_GRID;
class XSIGNALS_PANEL_MODEL;
class wxGridEvent;
class wxRadioButton;
class wxStaticText;


/**
 * kicad-custom xSignals: Board Setup ▸ Design Rules ▸ xSignals.  Mode, chain names and end pads;
 * a preview of the chains the edited settings give.  OK writes the project's settings and
 * rebuilds the board's chains.
 */
class PANEL_SETUP_XSIGNALS : public wxPanel
{
public:
    PANEL_SETUP_XSIGNALS( wxWindow* aParent, PCB_EDIT_FRAME* aFrame );
    ~PANEL_SETUP_XSIGNALS() override;

    bool TransferDataToWindow() override;
    bool TransferDataFromWindow() override;

    void ImportSettingsFrom( const XSIGNALS_SETTINGS& aSettings );

private:
    enum COLUMNS
    {
        COL_CHAIN = 0,
        COL_MEMBERS,
        COL_PARTS,
        COL_ENDS,
        COL_PAIR,
        COL_TOTAL,
        COL_NOTES,
        COL_COUNT
    };

    void loadModel( const XSIGNALS_SETTINGS& aSettings );
    void fillGrid();
    void onModeChanged( wxCommandEvent& aEvent );
    void onCellChanged( wxGridEvent& aEvent );

    PCB_EDIT_FRAME*                       m_frame;
    std::unique_ptr<XSIGNALS_PANEL_MODEL> m_model;
    std::vector<wxString>                 m_rowChains;
    bool                                  m_readOnly = false;

    wxStaticText*  m_readOnlyNotice;
    wxRadioButton* m_modeOff;
    wxRadioButton* m_modeAuto;
    wxRadioButton* m_modeMarked;
    WX_GRID*       m_grid;
    wxStaticText*  m_boardNotes;
};

#endif // PANEL_SETUP_XSIGNALS_H
