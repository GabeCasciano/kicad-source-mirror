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
 * @file grid_angle_panel.h
 * kicad-custom Grid Angle panel: saved grid angles (each with its grid origin) applied in one
 * click, an angle field, Align to footprint, Save current, Delete and Reset angle.
 */

#ifndef PCBNEW_WIDGETS_GRID_ANGLE_PANEL_H
#define PCBNEW_WIDGETS_GRID_ANGLE_PANEL_H

#include <array>
#include <memory>

#include <math/vector2d.h>
#include <wx/panel.h>

class GRID_ANGLE_PANEL_MODEL;
class PCB_EDIT_FRAME;
class wxButton;
class wxCommandEvent;
class wxListCtrl;
class wxListEvent;
class wxStaticText;
class wxTextCtrl;


class GRID_ANGLE_PANEL : public wxPanel
{
public:
    GRID_ANGLE_PANEL( wxWindow* aParent, PCB_EDIT_FRAME* aFrame );
    ~GRID_ANGLE_PANEL() override;

    /// The pane's default width, in DIP.
    static constexpr int PANE_WIDTH = 300;

    /// What the list loses of the pane's width, in DIP: its margins (2 x 5) and a scrollbar.
    static constexpr int LIST_CHROME = 30;

    /// The list's columns (marker, Name, Angle, Origin), in DIP.
    static constexpr std::array<int, 4> COLUMN_WIDTHS = { 20, 80, 50, 120 };

    /// Show the frame's current angle and origin and this project's saved entries.  The row of
    /// the current frame is marked and selected; nothing is applied.
    void SyncFromFrame();

private:
    void onAngleEnter( wxCommandEvent& aEvent );
    void onAlign( wxCommandEvent& aEvent );
    void onSave( wxCommandEvent& aEvent );
    void onDelete( wxCommandEvent& aEvent );
    void onReset( wxCommandEvent& aEvent );
    void onItemSelected( wxListEvent& aEvent );
    void onItemActivated( wxListEvent& aEvent );

    void     applyRow( int aRow );
    void     afterListEdit();
    void     updateButtons();
    int      selectedRow() const;
    double   currentAngleDeg() const;
    VECTOR2I currentOrigin() const;
    wxString formatOrigin( const VECTOR2I& aOrigin ) const;

    PCB_EDIT_FRAME*                         m_frame;
    std::unique_ptr<GRID_ANGLE_PANEL_MODEL> m_model;

    wxStaticText* m_nowText;
    wxTextCtrl*   m_angleCtrl;
    wxButton*     m_alignButton;
    wxListCtrl*   m_list;
    wxButton*     m_saveButton;
    wxButton*     m_deleteButton;
    wxButton*     m_resetButton;

    bool m_syncing;    ///< set while the list is refilled: selection events then apply nothing
};

#endif // PCBNEW_WIDGETS_GRID_ANGLE_PANEL_H
