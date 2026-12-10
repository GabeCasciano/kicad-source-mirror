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
 * @file pdn_panel.h
 * kicad-custom PDN IR drop: the dockable IR Drop panel (setup editing).
 */

#ifndef PCBNEW_WIDGETS_PDN_PANEL_H
#define PCBNEW_WIDGETS_PDN_PANEL_H

#include <memory>
#include <vector>

#include <wx/panel.h>

#include <board.h>

class NET_SELECTOR;
class PCB_EDIT_FRAME;
class PDN_PANEL_MODEL;
class WX_GRID;
class wxButton;
class wxChoice;
class wxCommandEvent;
class wxGridEvent;
class wxStaticText;
class wxTextCtrl;
struct PDN_ANALYSIS_SETTINGS;
enum class PDN_ROLE;


class PDN_PANEL : public wxPanel, public BOARD_LISTENER
{
public:
    PDN_PANEL( wxWindow* aParent, PCB_EDIT_FRAME* aFrame );
    ~PDN_PANEL() override;

    /// A new board or project: its setup, no results
    void OnBoardChanged();

    /// The panel was shown: catch up with the board
    void OnShowPanel();

    /// The active layer changed (the heatmap may follow it)
    void OnActiveLayerChanged();

    /// Stop a run and drop the results (and the heatmap)
    void ClearResults();

private:
    enum SOURCE_COLUMNS
    {
        SRC_PART = 0,
        SRC_PADS,
        SRC_VOLTS,
        SRC_COUNT
    };

    enum SINK_COLUMNS
    {
        SNK_PART = 0,
        SNK_PADS,
        SNK_AMPS,
        SNK_MIN_VOLTS,
        SNK_COUNT
    };

    void buildControls();
    void rebuildAnalysisChoice();
    void showAnalysis();           ///< the current analysis' controls and grids from the settings
    void fillGrids();
    void updateEnabled();
    void afterEdit();              ///< the setup changed: mark the board modified

    PDN_ANALYSIS_SETTINGS* current();
    bool                   readOnly() const;

    void addFromSelection( PDN_ROLE aRole );

    void onAnalysisChoice( wxCommandEvent& aEvent );
    void onAddAnalysis( wxCommandEvent& aEvent );
    void onRemoveAnalysis( wxCommandEvent& aEvent );
    void onRenameAnalysis( wxCommandEvent& aEvent );
    void onNetChanged( wxCommandEvent& aEvent );
    void onSettingChanged();
    void onGridChanged( wxGridEvent& aEvent );
    void onRemoveParts( wxCommandEvent& aEvent );

    PCB_EDIT_FRAME*                  m_frame;
    std::unique_ptr<PDN_PANEL_MODEL> m_model;
    int                              m_analysis = -1;
    bool                             m_updating = false;

    wxChoice*     m_analysisChoice = nullptr;
    wxButton*     m_addAnalysis = nullptr;
    wxButton*     m_removeAnalysis = nullptr;
    wxButton*     m_renameAnalysis = nullptr;
    NET_SELECTOR* m_netSelector = nullptr;
    NET_SELECTOR* m_returnSelector = nullptr;
    wxTextCtrl*   m_temperature = nullptr;
    wxTextCtrl*   m_resistivity = nullptr;
    wxTextCtrl*   m_plating = nullptr;
    wxTextCtrl*   m_mesh = nullptr;
    WX_GRID*      m_sources = nullptr;
    WX_GRID*      m_sinks = nullptr;
    wxButton*     m_addSource = nullptr;
    wxButton*     m_addSink = nullptr;
    wxButton*     m_removeParts = nullptr;
    wxStaticText* m_readOnlyNote = nullptr;
};

#endif // PCBNEW_WIDGETS_PDN_PANEL_H
