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

#include <map>
#include <vector>

#include <dialog_shim.h>
#include <si/si_session.h>

class PCB_EDIT_FRAME;
class NET_SELECTOR;
class WX_GRID;
class WX_INFOBAR;
class mpWindow;
class mpScaleX;
class mpScaleY;
class mpInfoLegend;
class mpFXYVector;
class wxButton;
class wxCheckBox;
class wxChoice;
class wxGridEvent;
class wxStaticText;
class wxTextCtrl;


/**
 * kicad-custom SI reflection analysis: the modeless Reflection Analysis dialog.  It edits the
 * session's setup (endpoints, series values, stimulus), runs it through the eeschema kiface's
 * ngspice and plots the probed waves with their edge metrics.
 */
class DIALOG_SI_REFLECTION : public DIALOG_SHIM
{
public:
    static const wxString WINDOW_NAME;

    DIALOG_SI_REFLECTION( PCB_EDIT_FRAME* aFrame, const wxString& aNet );

    /// Switch to another net (keeps the pair checkbox); nothing for an empty name
    void SetNet( const wxString& aNet );

private:
    void buildLayout();

    /// Load @a aNet into the session and the controls; false (and the infobar) on failure
    bool loadNet( const wxString& aNet, bool aDiffPair );

    void setupToControls();
    bool controlsToSetup( wxString* aError );
    void fillEndpointGrid();
    void fillSeriesGrid();
    wxString chainText() const;

    /// What the grids show of the board (pads, series parts and values, chain nets): only right
    /// after the session was refreshed
    wxString boardSignature() const;

    /// Show what Build's refresh found changed on the board
    void showBoardChanges();

    void showError( const wxString& aMessage );
    void clearResults();
    void showResults( const std::vector<SI_PROBE_RESULT>& aProbes );
    void appendLog( const wxString& aText );

    void onNetSelected( wxCommandEvent& aEvent );
    void onDiffPair( wxCommandEvent& aEvent );
    void onEndpointChanged( wxGridEvent& aEvent );
    void onRun( wxCommandEvent& aEvent );
    void onExport( wxCommandEvent& aEvent );
    void onCloseButton( wxCommandEvent& aEvent );
    void onClose( wxCloseEvent& aEvent );

    PCB_EDIT_FRAME* m_frame;
    wxString        m_net;
    SI_SESSION      m_session;
    bool            m_haveNet = false;
    wxString        m_ibisDir;

    std::map<wxString, wxString> m_seriesBoardValues;    ///< series part values as last shown
    wxString                     m_shownSignature;       ///< boardSignature() as last shown

    WX_INFOBAR*   m_infoBar = nullptr;
    NET_SELECTOR* m_netSelector = nullptr;
    wxCheckBox*   m_diffPair = nullptr;
    wxStaticText* m_chainLabel = nullptr;
    WX_GRID*      m_endpointGrid = nullptr;
    WX_GRID*      m_seriesGrid = nullptr;
    wxChoice*     m_edge = nullptr;
    wxTextCtrl*   m_vHigh = nullptr;
    wxTextCtrl*   m_tr = nullptr;
    wxCheckBox*   m_copperLoss = nullptr;
    wxButton*     m_runButton = nullptr;
    wxButton*     m_exportButton = nullptr;

    mpWindow*                 m_plot = nullptr;
    mpScaleX*                 m_axisX = nullptr;
    mpScaleY*                 m_axisY = nullptr;
    mpInfoLegend*             m_legend = nullptr;
    std::vector<mpFXYVector*> m_traces;

    WX_GRID*    m_metricsGrid = nullptr;
    wxTextCtrl* m_log = nullptr;
};

#endif // PCBNEW_DIALOGS_DIALOG_SI_REFLECTION_H
