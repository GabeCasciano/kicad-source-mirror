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
 * @file pdn_analysis.h
 * kicad-custom PDN IR drop: one analysis from its settings to its result.  PdnPrepare reads the
 * board (UI thread); PdnCompute meshes and solves from the prepared copy (any thread).
 */

#ifndef PDN_ANALYSIS_H
#define PDN_ANALYSIS_H

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <kiid.h>
#include <layer_ids.h>
#include <math/vector2d.h>
#include <project/pdn_settings.h>
#include <wx/string.h>

#include <pdn/pdn_field.h>
#include <pdn/pdn_mesher.h>
#include <pdn/pdn_problem.h>
#include <pdn/pdn_solver.h>

class BOARD;


/// The smallest mesh edge a setting can ask for; smaller values are raised to it.
constexpr double PDN_MIN_MESH_MM = 0.05;


struct PDN_RUN_OPTIONS
{
    PDN_MESH_OPTIONS   m_Mesh;
    PDN_SOLVER_OPTIONS m_Solver;
    size_t             m_MaxTriangles = 5'000'000;   ///< estimate over every layer of both nets; above: refused
};


PDN_RUN_OPTIONS PdnOptionsFromSettings( const PDN_ANALYSIS_SETTINGS& aSettings );


/// Resistivity at aTemperatureC from its 20 C value (alpha = 0.00393 / K)
double PdnResistivityAt( double aRho20OhmM, double aTemperatureC );


struct PDN_PREPARED
{
    PDN_PROBLEM                m_Power;
    std::optional<PDN_PROBLEM> m_Return;
    PDN_RUN_OPTIONS            m_Options;
    std::vector<wxString>      m_Errors;
    std::vector<wxString>      m_Warnings;
    std::vector<KIID>          m_StaleZones;
    std::string                m_StackupKey;   ///< PdnStackupKey at prepare time
};


struct PDN_SINK_RESULT
{
    wxString                                   m_Label;
    KIID                                       m_Item = niluuid;
    double                                     m_Amps = 0.0;
    wxString                                   m_WorstPad;
    double                                     m_WorstVolts = 0.0;   ///< power pad V - return pad V
    double                                     m_DropVolts = 0.0;    ///< nominal - worst
    std::vector<std::pair<wxString, double>>   m_PadVolts;           ///< per pad, as m_WorstVolts
    std::optional<double>                      m_MinVolts;
    std::optional<bool>                        m_Pass;
    bool                                       m_Connected = true;
};


struct PDN_SOURCE_RESULT
{
    wxString m_Label;
    KIID     m_Item = niluuid;
    double   m_Volts = 0.0;
    double   m_Amps = 0.0;
};


struct PDN_BARREL_RESULT
{
    KIID     m_Item = niluuid;
    VECTOR2I m_Pos;
    double   m_Amps = 0.0;   ///< max |I| over its segments
};


struct PDN_RESULT
{
    bool                              m_Cancelled = false;
    std::vector<wxString>             m_Errors;
    std::vector<wxString>             m_Warnings;
    std::vector<PDN_SINK_RESULT>      m_Sinks;
    std::vector<PDN_SOURCE_RESULT>    m_Sources;
    std::vector<PDN_BARREL_RESULT>    m_Barrels;        ///< sorted by |I|, highest first
    double                            m_TotalAmps = 0.0;
    double                            m_LossWatts = 0.0;
    double                            m_KclResidual = 0.0;
    double                            m_MaxJ = 0.0;     ///< A/mm^2
    PCB_LAYER_ID                      m_MaxJLayer = UNDEFINED_LAYER;
    VECTOR2I                          m_MaxJPos;
    size_t                            m_Unknowns = 0;
    double                            m_Seconds = 0.0;
    std::shared_ptr<const PDN_FIELD>  m_PowerField;
    std::shared_ptr<const PDN_FIELD>  m_ReturnField;
    std::string                       m_StackupKey;   ///< the board's PdnStackupKey when it was read
};


/**
 * Read everything the run needs from the board.  UI thread.  aCheckedStaleZones: the zones a
 * fill check (PdnRefillNetZones) found out of date and left so; without one, zones flagged
 * for a refill or never filled are reported.
 */
PDN_PREPARED PdnPrepare( const BOARD& aBoard, const PDN_ANALYSIS_SETTINGS& aSettings,
                         const std::vector<KIID>* aCheckedStaleZones = nullptr );

/// Mesh and solve.  Any thread.  aProgress gets 0..1 and returns false to cancel.
PDN_RESULT PdnCompute( const PDN_PREPARED& aPrepared, const std::function<bool( double )>& aProgress = {} );

PDN_RESULT PdnRun( const BOARD& aBoard, const PDN_ANALYSIS_SETTINGS& aSettings,
                   const std::function<bool( double )>& aProgress = {} );

#endif // PDN_ANALYSIS_H
