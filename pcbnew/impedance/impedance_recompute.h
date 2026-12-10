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


#ifndef PCBNEW_IMPEDANCE_IMPEDANCE_RECOMPUTE_H
#define PCBNEW_IMPEDANCE_IMPEDANCE_RECOMPUTE_H

#include <optional>

#include <wx/string.h>

#include <impedance/board_impedance.h>


/// SOLVE: find the unlocked width / gap; EVALUATE: keep the geometry, report its impedance
enum class IMPEDANCE_JOB_MODE
{
    EVALUATE,
    SOLVE
};


/// Status of one row of an impedance profile, in ascending severity
enum class IMPEDANCE_ROW_STATUS
{
    OK,
    EDITED_OUTSIDE,   ///< within tolerance, but the value was typed outside the panel
    AT_MINIMUM,       ///< clamped to the minimum width (or clearance), still within tolerance
    STALE,            ///< auto off and no longer within tolerance
    OUT_OF_TOLERANCE, ///< locked values no longer within tolerance
    CANT_MEET,        ///< clamped to the minimum and out of tolerance there
    INVALID           ///< can't be analysed (no target, no usable reference, ...)
};


/// One row of a profile to solve or evaluate: everything SolveImpedanceRow needs
struct IMPEDANCE_ROW_JOB
{
    wxString           Profile;
    PCB_LAYER_ID       Layer = UNDEFINED_LAYER;
    REFERENCE_LAYERS   Refs{ UNDEFINED_LAYER, UNDEFINED_LAYER };
    bool               Differential = false;
    double             Target = 0.0;           ///< Z0 (single) or Zdiff (pair), ohms
    double             TolerancePct = 10.0;
    IMPEDANCE_JOB_MODE Mode = IMPEDANCE_JOB_MODE::EVALUATE;
    bool               AutoOff = false;        ///< evaluating a profile whose auto is off
    int                Width = 0, Gap = 0;      ///< nm, the row's current values
    bool               WidthLocked = false, GapLocked = false, EditedOutside = false;
    int                MinWidth = 0;            ///< nm
    wxString           MinWidthSource;          ///< "board minimum" or the custom rule's name
    int                MinGap = 0;              ///< nm, the board's minimum clearance
    int                DefaultGap = 0;          ///< nm, the gap an unlocked pair row starts from
};


struct IMPEDANCE_ROW_SOLUTION
{
    wxString              Profile;
    PCB_LAYER_ID          Layer = UNDEFINED_LAYER;
    IMPEDANCE_JOB_MODE    Mode = IMPEDANCE_JOB_MODE::EVALUATE;
    int                   Width = 0, Gap = 0, Delay = 0;   ///< nm, nm, as/mm (KiCad's delay units)
    std::optional<double> Impedance;                      ///< achieved Z0 (single) or Zdiff (pair)
    IMPEDANCE_ROW_STATUS  Status = IMPEDANCE_ROW_STATUS::INVALID;
    std::optional<int>    NeededWidth;                    ///< nm, when clamped to the minimum
    wxString              Message;
};


/**
 * Solve (or evaluate) one profile row.  Thread-safe: it only reads aImpedance's snapshot.
 *
 * Single: the width is solved.  Differential: the gap is held (the locked gap, else the larger of
 * the default gap and the minimum clearance) and the width solved; a locked width solves the gap.
 * A width below the minimum is clamped to it, and a pair's unlocked gap is then re-solved.
 */
IMPEDANCE_ROW_SOLUTION SolveImpedanceRow( const BOARD_IMPEDANCE& aImpedance, const IMPEDANCE_ROW_JOB& aJob );

#endif // PCBNEW_IMPEDANCE_IMPEDANCE_RECOMPUTE_H
