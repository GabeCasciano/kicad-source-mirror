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
 * @file pdn_panel_model.h
 * kicad-custom PDN IR drop: what the IR-drop panel shows and edits, without any window: setup
 * from the selection, the sink table, CSV, staleness after board edits, number formats.
 */

#ifndef PDN_PANEL_MODEL_H
#define PDN_PANEL_MODEL_H

#include <functional>
#include <optional>
#include <set>
#include <vector>

#include <kiid.h>
#include <project/pdn_settings.h>
#include <wx/string.h>

#include <pdn/pdn_analysis.h>

class BOARD;
class BOARD_ITEM;


enum class PDN_ROLE
{
    SOURCE,
    SINK
};


/// One row of the sink table, formatted for display
struct PDN_SINK_ROW
{
    wxString m_Part;
    wxString m_Pads;
    wxString m_Current;
    wxString m_WorstPad;
    wxString m_Volts;
    wxString m_Drop;
    wxString m_DropPct;
    wxString m_MinVolts;
    wxString m_Status;     ///< "PASS", "FAIL", "—" or "not connected"
    KIID     m_Item = niluuid;
};


class PDN_PANEL_MODEL
{
public:
    explicit PDN_PANEL_MODEL( PDN_SETTINGS& aSettings );

    /// Settings read through aSettings on every use: the open project's, whichever that is
    explicit PDN_PANEL_MODEL( std::function<PDN_SETTINGS&()> aSettings );

    PDN_SETTINGS&       Settings() { return m_settings(); }
    const PDN_SETTINGS& Settings() const { return m_settings(); }

    /**
     * Add the selected footprints (all their pads on the net) or pads (merged per footprint)
     * to analysis aAnalysis as sources or sinks.  Footprints already in that list are left
     * alone.  False with aError set if a part has none of its pads on the analysis' net (the
     * other parts are still added) or the setup is read-only.
     */
    bool AddFromSelection( int aAnalysis, PDN_ROLE aRole, const std::vector<BOARD_ITEM*>& aItems,
                           const BOARD& aBoard, wxString* aError );

    /// A new analysis of aNet (name = net, return net "GND" if the board has it); its index
    int AddAnalysis( const BOARD& aBoard, const wxString& aNet );

    /// A run of aAnalysis starts reading the board: copper edits, and edits of that analysis'
    /// setup (any analysis' when aAnalysis < 0), from now on make its result stale
    void BeginRun( int aAnalysis = -1 );

    void              SetResult( int aAnalysis, PDN_RESULT aResult );
    void              ClearResult();
    const PDN_RESULT* Result() const { return m_result ? &*m_result : nullptr; }
    int               ResultAnalysis() const { return m_resultAnalysis; }

    /// Copper changed after the run: the result no longer matches the board
    void NoteBoardChange( const std::vector<BOARD_ITEM*>& aItems );

    /// The board was modified (any commit, Board Setup): fills unchecked, stale if the stackup changed
    void NoteBoardModified( const BOARD& aBoard );

    /// Stale if the result was computed for another stackup than aBoard's
    void CheckStackup( const BOARD& aBoard );

    /// Analysis aAnalysis' setup was edited: its result no longer matches
    void NoteSetupChange( int aAnalysis );

    /// The zone fills of aNetCodes have not been checked since the board last changed
    bool NeedsZoneCheck( const std::set<int>& aNetCodes ) const;
    void ZoneCheckDone( const std::set<int>& aNetCodes );
    bool IsStale() const { return m_result && m_stale; }

    std::vector<PDN_SINK_ROW> SinkRows() const;
    wxString                  ToCsv() const;

    /// "+3V3" -> 3.3, "VCC_1V8" -> 1.8, "+5V" -> 5; nullopt if the name holds no voltage
    static std::optional<double> GuessVoltage( const wxString& aNetName );

    static wxString FormatVolts( double aVolts );
    static wxString FormatAmps( double aAmps );
    static wxString FormatCurrentDensity( double aAmpsPerMm2 );

private:
    double nominalVolts() const;

    std::function<PDN_SETTINGS&()> m_settings;
    std::optional<PDN_RESULT>      m_result;
    int                            m_resultAnalysis = -1;
    bool                           m_stale = false;
    bool                           m_running = false;
    int                            m_runAnalysis = -1;
    bool                           m_changedInRun = false;
    std::set<int>                  m_checkedNets;   ///< nets whose zone fills matched the board
};

#endif // PDN_PANEL_MODEL_H
