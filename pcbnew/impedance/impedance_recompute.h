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

#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include <wx/string.h>

#include <impedance/board_impedance.h>

class BOARD;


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
    bool                  WidthSolved = false;            ///< Width is the solver's (not kept)
    bool                  GapSolved = false;              ///< Gap is the solver's (not kept)
};


/**
 * Solve (or evaluate) one profile row.  Thread-safe: it only reads aImpedance's snapshot.
 *
 * Single: the width is solved.  Differential: the gap is held (the locked gap, else the larger of
 * the default gap and the minimum clearance) and the width solved; a locked width solves the gap.
 * A width below the minimum is clamped to it, and a pair's unlocked gap is then re-solved.
 */
IMPEDANCE_ROW_SOLUTION SolveImpedanceRow( const BOARD_IMPEDANCE& aImpedance, const IMPEDANCE_ROW_JOB& aJob );


/// The minimum width and gap of a profile row, and the gap a pair row starts from
struct IMPEDANCE_ROW_LIMITS
{
    int      MinWidth = 0;   ///< nm
    wxString MinWidthSource; ///< "board minimum" or the custom rule's name
    int      MinGap = 0;     ///< nm, the board's minimum clearance
    int      DefaultGap = 0; ///< nm
};


/**
 * MinWidth: the board's minimum track width, raised by a custom rule's track_width minimum for a
 * net of a netclass linked to aProfile on aLayer (the tuning profile's own implicit rule is left
 * out: it would make the minimum depend on the width it limits).  MinGap: the board's minimum
 * clearance.  DefaultGap: the larger of the minimum clearance and the diff-pair gap of the
 * (alphabetically) first linked netclass that has one.
 */
IMPEDANCE_ROW_LIMITS GetImpedanceRowLimits( const BOARD& aBoard, const wxString& aProfile, PCB_LAYER_ID aLayer );


/// One value a recompute changed
struct IMPEDANCE_CHANGE
{
    wxString     Profile;
    PCB_LAYER_ID Layer = UNDEFINED_LAYER;
    int          OldWidth = 0, NewWidth = 0, OldGap = 0, NewGap = 0;
};


/// Store aEntry in aProfile's row for its layer (added if missing), in the list and the lookup map
void SetProfileRow( TUNING_PROFILE& aProfile, const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& aEntry );


/**
 * Recomputes managed impedance profiles from the stackup.  Construction takes a snapshot (the
 * board adapter, the tuning profiles, the panel's data and every row's limits) on the caller's
 * thread; the solves can then run on the thread pool while the board is edited.
 */
class IMPEDANCE_RECOMPUTE
{
public:
    explicit IMPEDANCE_RECOMPUTE( const BOARD& aBoard );

    /**
     * Jobs for the rows of managed profiles with auto on (only aProfile when given).  Unless
     * aForce, a profile is planned only when its stackup fingerprint changed or an unlocked row
     * has never been computed.
     */
    std::vector<IMPEDANCE_ROW_JOB> PlanJobs( bool aForce, const wxString& aProfile = wxEmptyString ) const;

    /// EVALUATE jobs for every row of aProfile, managed or not
    std::vector<IMPEDANCE_ROW_JOB> PlanEvaluation( const wxString& aProfile ) const;

    /// Solve every job on the thread pool and wait.  Not from a pool thread.
    std::vector<IMPEDANCE_ROW_SOLUTION> SolveAll( const std::vector<IMPEDANCE_ROW_JOB>& aJobs ) const;

    /// Solve every job on the thread pool; aDone gets the solutions (in job order) on a worker
    /// thread, or at once on this thread when there are no jobs
    void SolveAllAsync( std::vector<IMPEDANCE_ROW_JOB>                           aJobs,
                        std::function<void( std::vector<IMPEDANCE_ROW_SOLUTION> )> aDone ) const;

    /**
     * Write SOLVE solutions (other than INVALID) into the profiles: width, gap and delay, and
     * the solved values as the rows' last computed ones.  Every managed profile with a solution
     * gets aFingerprint.
     * @return the values that changed
     */
    static std::vector<IMPEDANCE_CHANGE> Apply( const std::vector<IMPEDANCE_ROW_SOLUTION>& aSolutions,
                                                const wxString& aFingerprint, TUNING_PROFILES& aProfiles,
                                                IMPEDANCE_PROJECT_DATA& aData );

    std::shared_ptr<const BOARD_IMPEDANCE> Impedance() const { return m_impedance; }

private:
    IMPEDANCE_ROW_JOB makeJob( const TUNING_PROFILE& aProfile, const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& aEntry,
                               const IMPEDANCE_PROFILE_DATA* aData ) const;

    std::shared_ptr<const BOARD_IMPEDANCE>                         m_impedance;
    std::vector<TUNING_PROFILE>                                    m_profiles;
    IMPEDANCE_PROJECT_DATA                                         m_data;
    std::map<std::pair<wxString, PCB_LAYER_ID>, IMPEDANCE_ROW_LIMITS> m_limits;
};


/**
 * Recompute the managed auto profiles of aBoard's project whose stackup changed (all of them
 * when aForce), on the thread pool, blocking.  Entries of profiles that no longer exist are
 * dropped first.  Does nothing at all (and returns nothing) when no profile is managed with
 * auto on.
 * @return the values that changed
 */
std::vector<IMPEDANCE_CHANGE> RecomputeImpedanceProfiles( BOARD& aBoard, bool aForce = false );

#endif // PCBNEW_IMPEDANCE_IMPEDANCE_RECOMPUTE_H
