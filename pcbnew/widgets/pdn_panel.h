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
 * kicad-custom PDN IR drop: the dockable IR Drop panel (setup, run, results, heatmap).
 */

#ifndef PCBNEW_WIDGETS_PDN_PANEL_H
#define PCBNEW_WIDGETS_PDN_PANEL_H

#include <future>
#include <memory>
#include <set>
#include <vector>

#include <wx/panel.h>
#include <wx/timer.h>

#include <board.h>

class NET_SELECTOR;
class PCB_EDIT_FRAME;
class PDN_HEATMAP_ITEM;
class PDN_PANEL_MODEL;
class WX_GRID;
class wxButton;
class wxChoice;
class wxCommandEvent;
class wxGauge;
class wxGridEvent;
class wxNotebook;
class wxSlider;
class wxStaticText;
class wxTextCtrl;
struct PDN_ANALYSIS_SETTINGS;
struct PDN_FIELD;
struct PDN_PREPARED;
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

    /// The frame marked the board modified (any commit, Board Setup)
    void OnBoardModified();

    // BOARD_LISTENER: copper edits make the result stale
    void OnBoardItemAdded( BOARD& aBoard, BOARD_ITEM* aItem ) override;
    void OnBoardItemsAdded( BOARD& aBoard, std::vector<BOARD_ITEM*>& aItems ) override;
    void OnBoardItemRemoved( BOARD& aBoard, BOARD_ITEM* aItem ) override;
    void OnBoardItemsRemoved( BOARD& aBoard, std::vector<BOARD_ITEM*>& aItems ) override;
    void OnBoardItemChanged( BOARD& aBoard, BOARD_ITEM* aItem ) override;
    void OnBoardItemsChanged( BOARD& aBoard, std::vector<BOARD_ITEM*>& aItems ) override;
    void OnBoardCompositeUpdate( BOARD& aBoard, std::vector<BOARD_ITEM*>& aAdded, std::vector<BOARD_ITEM*>& aRemoved,
                                 std::vector<BOARD_ITEM*>& aChanged ) override;

private:
    struct JOB;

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
    void afterEdit();              ///< the setup changed: result stale, project modified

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

    // Running
    bool prepare( const PDN_ANALYSIS_SETTINGS& aSettings, const std::vector<KIID>& aStaleZones,
                  PDN_PREPARED& aOut );

    /// Refill aNets' zones and compare; offers to keep the refill.  The zones left out of date.
    std::vector<KIID> checkZoneFills( const std::set<int>& aNets );
    void              onRun();
    void cancelJob( bool aWait );
    void finishRun();
    void onTimer( wxTimerEvent& aEvent );
    void noteChange( const std::vector<BOARD_ITEM*>& aItems );

    // Results, map and cursor
    void                             showResults();
    void                             onResultRowSelected( wxGridEvent& aEvent );
    void                             onExportCsv();
    std::shared_ptr<const PDN_FIELD> shownField() const;
    PCB_LAYER_ID                     shownLayer() const;
    void                             updateHeatmap();
    void                             removeHeatmap();
    void                             updateCursorReadout();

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

    wxButton*     m_run = nullptr;
    wxButton*     m_cancel = nullptr;
    wxGauge*      m_gauge = nullptr;
    wxPanel*      m_staleBar = nullptr;
    wxNotebook*   m_book = nullptr;
    wxChoice*     m_quantityChoice = nullptr;
    wxChoice*     m_netChoice = nullptr;
    wxChoice*     m_layerChoice = nullptr;
    wxSlider*     m_opacity = nullptr;
    wxPanel*      m_colourBar = nullptr;
    wxStaticText* m_rangeMin = nullptr;
    wxStaticText* m_rangeMax = nullptr;
    wxStaticText* m_cursorText = nullptr;
    wxNotebook*   m_resultsBook = nullptr;
    WX_GRID*      m_sinkResults = nullptr;
    WX_GRID*      m_sourceResults = nullptr;
    WX_GRID*      m_viaResults = nullptr;
    wxTextCtrl*   m_summary = nullptr;
    wxButton*     m_exportCsv = nullptr;

    std::shared_ptr<JOB>              m_job;
    std::future<void>                 m_future;
    wxTimer                           m_timer;
    std::unique_ptr<PDN_HEATMAP_ITEM> m_heatmap;
    bool                              m_heatmapInView = false;
    std::vector<PCB_LAYER_ID>         m_layerIds;      ///< layer choices after "Active layer"
    std::vector<KIID>                 m_sinkItems;
    std::vector<KIID>                 m_sourceItems;
    std::vector<KIID>                 m_viaItems;
};

#endif // PCBNEW_WIDGETS_PDN_PANEL_H
