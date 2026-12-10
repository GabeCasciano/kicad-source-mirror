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

#ifndef PCBNEW_WIDGETS_PCB_IMPEDANCE_PANEL_H
#define PCBNEW_WIDGETS_PCB_IMPEDANCE_PANEL_H

#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#include <wx/panel.h>

#include <impedance/impedance_panel_model.h>
#include <impedance/impedance_selection.h>

class IMPEDANCE_BAR_CTRL;
class PCB_EDIT_FRAME;
class PCB_TRACK;
class UNIT_BINDER;
class WX_GRID;
class wxBitmapButton;
class wxFlexGridSizer;
class wxButton;
class wxCheckBox;
class wxChoice;
class wxCollapsiblePane;
class wxGridEvent;
class wxRadioButton;
class wxScrolledWindow;
class wxStaticText;
class wxTextCtrl;


/**
 * kicad-custom impedance profiles: the dockable Impedance panel.  Edits the project's tuning
 * profiles through IMPEDANCE_PANEL_MODEL, solves managed auto profiles in the background, and
 * shows the selected tracks' impedance against their profile's target.
 */
class PCB_IMPEDANCE_PANEL : public wxPanel
{
public:
    PCB_IMPEDANCE_PANEL( wxWindow* aParent, PCB_EDIT_FRAME* aFrame );
    ~PCB_IMPEDANCE_PANEL() override;

    /// A new board, or Board Setup changed the stackup or the profiles
    void OnBoardChanged();

    /// The panel was shown: catch up with the board and the selection
    void OnShowPanel();

    void OnSelectionChanged( const std::vector<const PCB_TRACK*>& aTracks );

    /// The cache stored new results: refresh the selection list
    void OnImpedanceResults();

    /// Row changes made by a recompute (the banner)
    void SetPendingChanges( std::vector<IMPEDANCE_CHANGE> aChanges );

private:
    enum COLUMNS
    {
        COL_LAYER = 0,
        COL_TOP_REF,
        COL_BOTTOM_REF,
        COL_MODEL,
        COL_WIDTH,
        COL_WIDTH_LOCK,
        COL_GAP,
        COL_GAP_LOCK,
        COL_Z,
        COL_STATUS,
        COL_DELAY,
        COL_COUNT
    };

    void buildControls();
    void rebuildProfileChoice();
    void showProfile();          ///< the current profile's controls and grid from the model
    void fillGrid( const IMPEDANCE_PROFILE_VIEW& aView );
    void fillSelection();
    void updateFab();

    /// Solve (managed, Auto on) or evaluate the current profile in the background
    void runSolve();
    void onSolved( uint64_t aGeneration, const wxString& aProfile, bool aApply, const wxString& aFingerprint,
                   std::vector<IMPEDANCE_ROW_SOLUTION> aSolutions );

    /// After a model edit: write it to the board, then solve or evaluate again
    void afterEdit();

    PCB_LAYER_ID rowLayer( int aRow ) const;
    PCB_LAYER_ID layerFromName( const wxString& aName ) const;

    void onProfileChoice( wxCommandEvent& aEvent );
    void onNewProfile( wxCommandEvent& aEvent );
    void onDuplicateProfile( wxCommandEvent& aEvent );
    void onDeleteProfile( wxCommandEvent& aEvent );
    void onType( wxCommandEvent& aEvent );
    void onTargetOrTolerance();
    void onAuto( wxCommandEvent& aEvent );
    void onBannerOk( wxCommandEvent& aEvent );
    void onGridChanged( wxGridEvent& aEvent );
    void onAddRow( wxCommandEvent& aEvent );
    void onRemoveRow( wxCommandEvent& aEvent );
    void onFabChanged();
    void onFabReset( wxCommandEvent& aEvent );
    void onRoutingMeter( wxCommandEvent& aEvent );

    PCB_EDIT_FRAME*                        m_frame;
    std::unique_ptr<IMPEDANCE_PANEL_MODEL> m_model;
    wxString                               m_profile;
    std::vector<IMPEDANCE_ROW_SOLUTION>    m_latest;
    uint64_t                               m_solveGeneration = 0;
    uint64_t                               m_boardGeneration = 0;   ///< older solves are for an old board
    std::map<wxString, uint64_t>           m_profileGeneration;     ///< each profile's latest solve
    std::vector<IMPEDANCE_SELECTION_GROUP> m_groups;
    bool                                   m_filling = false;   ///< ignore control events while filling
    std::vector<PCB_LAYER_ID>              m_rowLayers;         ///< grid row → layer
    std::vector<wxString>                  m_rowTooltips;       ///< grid row → status tooltip

    // Background solves still to report (the destructor waits for them)
    std::mutex              m_asyncMutex;
    std::condition_variable m_asyncIdle;
    int                     m_asyncInFlight = 0;
    bool                    m_closing = false;

    wxChoice*          m_profileChoice = nullptr;
    wxButton*          m_newButton = nullptr;
    wxButton*          m_duplicateButton = nullptr;
    wxButton*          m_deleteButton = nullptr;
    wxRadioButton*     m_singleRadio = nullptr;
    wxRadioButton*     m_diffRadio = nullptr;
    wxTextCtrl*        m_targetCtrl = nullptr;
    wxTextCtrl*        m_toleranceCtrl = nullptr;
    wxStaticText*      m_netclassesLabel = nullptr;
    wxCheckBox*        m_autoCheck = nullptr;
    wxPanel*           m_banner = nullptr;
    wxStaticText*      m_bannerText = nullptr;
    WX_GRID*           m_grid = nullptr;
    wxBitmapButton*    m_addRowButton = nullptr;
    wxBitmapButton*    m_removeRowButton = nullptr;
    wxCollapsiblePane* m_fabPane = nullptr;
    wxTextCtrl*        m_etchCtrl = nullptr;
    wxTextCtrl*        m_maskOverCtrl = nullptr;
    wxTextCtrl*        m_maskBetweenCtrl = nullptr;
    std::unique_ptr<UNIT_BINDER> m_etch, m_maskOver, m_maskBetween;
    wxCheckBox*        m_routingMeterCheck = nullptr;
    wxScrolledWindow*  m_selectionWindow = nullptr;
    wxFlexGridSizer*   m_selectionSizer = nullptr;
    wxStaticText*      m_selectionEmpty = nullptr;
};

#endif // PCBNEW_WIDGETS_PCB_IMPEDANCE_PANEL_H
