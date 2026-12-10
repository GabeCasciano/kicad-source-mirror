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


#include <impedance/impedance_recompute.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <future>
#include <limits>
#include <set>

#include <wx/intl.h>

#include <board.h>
#include <board_design_settings.h>
#include <drc/drc_engine.h>
#include <drc/drc_rule.h>
#include <lset.h>
#include <math/util.h>
#include <netclass.h>
#include <netinfo.h>
#include <pcb_track.h>
#include <project.h>
#include <project/net_settings.h>
#include <project/project_file.h>
#include <thread_pool.h>


namespace
{

/// KiCad's delay unit per ps/mm (pcbIUScale.IU_PER_PS_PER_MM)
constexpr double DELAY_PER_PS_PER_MM = 1e6;


wxString formatMm( int aNm )
{
    return wxString::Format( wxS( "%.3f mm" ), aNm / 1e6 );
}


wxString formatZ( double aOhms )
{
    return wxString::Format( wxS( "%.1f " ), aOhms ) + wxString::FromUTF8( "\xCE\xA9" );
}


bool withinTolerance( double aZ, double aTarget, double aTolerancePct )
{
    return std::abs( aZ - aTarget ) / aTarget <= aTolerancePct / 100.0 + 1e-9;
}

} // namespace


IMPEDANCE_ROW_SOLUTION SolveImpedanceRow( const BOARD_IMPEDANCE& aImpedance, const IMPEDANCE_ROW_JOB& aJob )
{
    using STATUS = IMPEDANCE_ROW_STATUS;

    IMPEDANCE_ROW_SOLUTION s;
    s.Profile = aJob.Profile;
    s.Layer = aJob.Layer;
    s.Mode = aJob.Mode;
    s.Width = aJob.Width;
    s.Gap = aJob.Gap;

    const bool   pair = aJob.Differential;

    s.WidthSolved = aJob.Mode == IMPEDANCE_JOB_MODE::SOLVE && !aJob.WidthLocked;
    s.GapSolved = aJob.Mode == IMPEDANCE_JOB_MODE::SOLVE && pair && !aJob.GapLocked;
    const double target = aJob.Target;
    const double tol = std::clamp( std::isfinite( aJob.TolerancePct ) ? aJob.TolerancePct : 10.0,
                                   IMPEDANCE_PROJECT_DATA::MIN_TOLERANCE_PCT,
                                   IMPEDANCE_PROJECT_DATA::MAX_TOLERANCE_PCT );

    if( !std::isfinite( target ) || !( target > 0.0 ) )
    {
        s.Message = _( "No target impedance" );
        return s;
    }

    if( aImpedance.CopperIndex( aJob.Layer ) < 0
        || aImpedance.GetModel( aJob.Layer, aJob.Refs ) == IMPEDANCE_MODEL::NONE )
    {
        const int width = aJob.Width > 0 ? aJob.Width : std::max( aJob.MinWidth, 100000 );
        s.Message = aImpedance.Analyse( aJob.Layer, width, {}, aJob.Refs ).error;
        return s;
    }

    auto analyse = [&]( int aWidth, int aGap )
    {
        return aImpedance.Analyse( aJob.Layer, aWidth, pair ? std::optional<int>( aGap ) : std::nullopt, aJob.Refs );
    };

    auto impedanceOf = [&]( const LINE_IMPEDANCE& aResult )
    {
        if( !aResult.valid )
            return std::numeric_limits<double>::quiet_NaN();

        return pair ? aResult.zdiff.value_or( std::numeric_limits<double>::quiet_NaN() ) : aResult.z0;
    };

    // The final geometry: analysed for the impedance and delay, and the status from the tolerance
    auto finish = [&]( int aWidth, int aGap, STATUS aIfWithin, STATUS aIfNot, const wxString& aWhy )
    {
        const LINE_IMPEDANCE r = analyse( aWidth, aGap );
        const double         z = impedanceOf( r );

        if( !std::isfinite( z ) )
        {
            s.Status = STATUS::INVALID;
            s.Message = r.valid ? wxString( _( "No gap for the pair" ) ) : r.error;
            return s;
        }

        s.Width = aWidth;
        s.Gap = pair ? aGap : aJob.Gap;
        s.Delay = KiROUND( r.delay_ps_per_mm * DELAY_PER_PS_PER_MM );
        s.Impedance = z;
        s.Status = withinTolerance( z, target, tol ) ? aIfWithin : aIfNot;

        if( s.Status == STATUS::OK && aJob.EditedOutside )
            s.Status = STATUS::EDITED_OUTSIDE;

        if( aWhy.IsEmpty() )
        {
            s.Message = wxString::Format( _( "Gives %s (target %s ± %g%%)" ), formatZ( z ), formatZ( target ), tol );
        }
        else
        {
            s.Message = wxString::Format( _( "%s gives %s" ), aWhy, formatZ( z ) );
        }

        if( aJob.EditedOutside )
            s.Message = _( "Edited outside the panel." ) + wxS( " " ) + s.Message;

        return s;
    };

    const wxString minimumText =
            wxString::Format( _( "minimum %s (%s)" ), formatMm( aJob.MinWidth ), aJob.MinWidthSource );

    auto clampWhy = [&]( std::optional<int> aNeeded )
    {
        if( aNeeded )
            return wxString::Format( _( "Needs %s; %s" ), formatMm( *aNeeded ), minimumText );

        return wxString::Format( _( "Needs a narrower trace; %s" ), minimumText );
    };

    // Keep the geometry, only report its impedance
    if( aJob.Mode == IMPEDANCE_JOB_MODE::EVALUATE || ( aJob.WidthLocked && ( !pair || aJob.GapLocked ) ) )
    {
        return finish( aJob.Width, aJob.Gap, STATUS::OK, aJob.AutoOff ? STATUS::STALE : STATUS::OUT_OF_TOLERANCE,
                       wxEmptyString );
    }

    // A pair with a locked width: solve the gap
    if( pair && aJob.WidthLocked )
    {
        const std::optional<int> g = aImpedance.SolveGap( aJob.Layer, aJob.Width, aJob.Refs, target );

        if( g && *g >= aJob.MinGap )
            return finish( aJob.Width, *g, STATUS::OK, STATUS::OUT_OF_TOLERANCE, wxEmptyString );

        if( g )
        {
            return finish( aJob.Width, aJob.MinGap, STATUS::AT_MINIMUM, STATUS::CANT_MEET,
                           wxString::Format( _( "Needs a gap of %s; minimum clearance %s" ), formatMm( *g ),
                                             formatMm( aJob.MinGap ) ) );
        }

        const int gap = std::max( aJob.Gap > 0 ? aJob.Gap : aJob.DefaultGap, aJob.MinGap );
        return finish( aJob.Width, gap, STATUS::OK, STATUS::CANT_MEET,
                       wxString::Format( _( "No gap reaches the target; gap %s" ), formatMm( gap ) ) );
    }

    // The width is solved: a single trace, or a pair at its held gap
    const int gap0 = pair ? ( aJob.GapLocked ? aJob.Gap : std::max( aJob.DefaultGap, aJob.MinGap ) ) : 0;

    if( pair && gap0 <= 0 )
    {
        s.Status = STATUS::INVALID;
        s.Message = _( "No gap for the pair" );
        return s;
    }

    const std::optional<int> w =
            aImpedance.SolveWidth( aJob.Layer, pair ? std::optional<int>( gap0 ) : std::nullopt, aJob.Refs, target );

    if( w && *w >= aJob.MinWidth )
        return finish( *w, gap0, STATUS::OK, STATUS::OUT_OF_TOLERANCE, wxEmptyString );

    const double zAtMin = aJob.MinWidth > 0 ? impedanceOf( analyse( aJob.MinWidth, gap0 ) )
                                            : std::numeric_limits<double>::quiet_NaN();

    if( !w && !( zAtMin < target ) )
    {
        // Only a trace wider than any the stackup allows would do (or nothing could be analysed)
        const int width = aJob.Width > 0 ? aJob.Width : std::max( aJob.MinWidth, 1 );

        return finish( width, pair ? gap0 : aJob.Gap, STATUS::CANT_MEET, STATUS::CANT_MEET,
                       wxString::Format( _( "No width reaches %s on this layer; %s" ), formatZ( target ),
                                         formatMm( width ) ) );
    }

    s.NeededWidth = w;

    if( pair && !aJob.GapLocked )
    {
        // The width is at its minimum: open the gap up to still reach the target
        const std::optional<int> g = aImpedance.SolveGap( aJob.Layer, aJob.MinWidth, aJob.Refs, target );

        if( g && *g >= aJob.MinGap )
        {
            return finish( aJob.MinWidth, *g, STATUS::AT_MINIMUM, STATUS::CANT_MEET,
                           clampWhy( w ) + wxString::Format( _( ", gap %s" ), formatMm( *g ) ) );
        }

        if( g )
        {
            return finish( aJob.MinWidth, aJob.MinGap, STATUS::AT_MINIMUM, STATUS::CANT_MEET,
                           clampWhy( w ) + wxString::Format( _( ", gap at the minimum clearance %s" ),
                                                             formatMm( aJob.MinGap ) ) );
        }
    }

    return finish( aJob.MinWidth, gap0, STATUS::AT_MINIMUM, STATUS::CANT_MEET, clampWhy( w ) );
}


IMPEDANCE_ROW_LIMITS GetImpedanceRowLimits( const BOARD& aBoard, const wxString& aProfile, PCB_LAYER_ID aLayer )
{
    const BOARD_DESIGN_SETTINGS& bds = aBoard.GetDesignSettings();

    IMPEDANCE_ROW_LIMITS limits;
    limits.MinWidth = bds.m_TrackMinWidth;
    limits.MinWidthSource = _( "board minimum" );
    limits.MinGap = bds.m_MinClearance;
    limits.DefaultGap = bds.m_MinClearance;

    // The first linked netclass (by name) with a diff-pair gap
    std::map<wxString, NETCLASS*> linked;

    if( bds.m_NetSettings )
    {
        if( const std::shared_ptr<NETCLASS>& nc = bds.m_NetSettings->GetDefaultNetclass() )
            linked[nc->GetName()] = nc.get();

        for( const auto& [name, nc] : bds.m_NetSettings->GetNetclasses() )
            linked[name] = nc.get();
    }

    for( const auto& [name, nc] : linked )
    {
        if( nc && nc->HasTuningProfile() && nc->GetTuningProfile() == aProfile && nc->HasDiffPairGap() )
        {
            limits.DefaultGap = std::max( nc->GetDiffPairGap(), bds.m_MinClearance );
            break;
        }
    }

    if( !bds.m_DRCEngine )
        return limits;

    // A custom rule's minimum, as the router would see it for a net of this profile
    NETINFO_ITEM* net = nullptr;

    for( NETINFO_ITEM* candidate : aBoard.GetNetInfo() )
    {
        NETCLASS* nc = candidate && candidate->GetNetCode() > 0 ? candidate->GetNetClass() : nullptr;

        if( nc && nc->HasTuningProfile() && nc->GetTuningProfile() == aProfile )
        {
            net = candidate;
            break;
        }
    }

    PCB_TRACK dummy( const_cast<BOARD*>( &aBoard ) );   // rule conditions read the board
    dummy.SetLayer( aLayer );

    if( net )
        dummy.SetNet( net );

    const DRC_CONSTRAINT constraint = bds.m_DRCEngine->EvalRules( TRACK_WIDTH_CONSTRAINT, &dummy, nullptr, aLayer );
    const DRC_RULE*      rule = constraint.GetParentRule();

    if( !rule || rule->GetImplicitSource() == DRC_IMPLICIT_SOURCE::TUNING_PROFILE )
        return limits;

    for( const DRC_CONSTRAINT& c : rule->m_Constraints )
    {
        if( c.m_Type == TRACK_WIDTH_CONSTRAINT && c.GetValue().HasMin() && c.GetValue().Min() > limits.MinWidth )
        {
            limits.MinWidth = c.GetValue().Min();

            if( !rule->IsImplicit() )
                limits.MinWidthSource = rule->m_Name;
        }
    }

    return limits;
}


void SetProfileRow( TUNING_PROFILE& aProfile, const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& aEntry )
{
    bool found = false;

    for( DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& entry : aProfile.m_TrackPropagationEntries )
    {
        if( entry.GetSignalLayer() == aEntry.GetSignalLayer() )
        {
            entry = aEntry;
            found = true;
        }
    }

    if( !found )
        aProfile.m_TrackPropagationEntries.push_back( aEntry );

    aProfile.m_TrackPropagationEntriesMap[aEntry.GetSignalLayer()] = aEntry;
}


IMPEDANCE_RECOMPUTE::IMPEDANCE_RECOMPUTE( const BOARD& aBoard ) :
        m_impedance( std::make_shared<BOARD_IMPEDANCE>( aBoard ) )
{
    PROJECT* project = aBoard.GetProject();

    if( !project )
        return;

    PROJECT_FILE& file = project->GetProjectFile();

    if( file.TuningProfileParameters() )
        m_profiles = file.TuningProfileParameters()->GetTuningProfiles();

    m_data = file.m_ImpedanceData;

    for( const TUNING_PROFILE& profile : m_profiles )
    {
        for( const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& entry : profile.m_TrackPropagationEntries )
        {
            m_limits[{ profile.m_ProfileName, entry.GetSignalLayer() }] =
                    GetImpedanceRowLimits( aBoard, profile.m_ProfileName, entry.GetSignalLayer() );
        }
    }
}


IMPEDANCE_ROW_JOB IMPEDANCE_RECOMPUTE::makeJob( const TUNING_PROFILE&                        aProfile,
                                                const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& aEntry,
                                                const IMPEDANCE_PROFILE_DATA*                aData ) const
{
    const PCB_LAYER_ID layer = aEntry.GetSignalLayer();

    IMPEDANCE_ROW_JOB job;
    job.Profile = aProfile.m_ProfileName;
    job.Layer = layer;
    job.Differential = aProfile.m_Type == TUNING_PROFILE::PROFILE_TYPE::DIFFERENTIAL;
    job.Target = aProfile.m_TargetImpedance;
    job.Width = aEntry.GetWidth();
    job.Gap = aEntry.GetDiffPairGap();
    job.Refs = { aEntry.GetTopReferenceLayer(), aEntry.GetBottomReferenceLayer() };

    if( job.Refs.first == UNDEFINED_LAYER && job.Refs.second == UNDEFINED_LAYER )
        job.Refs = m_impedance->GetReferenceLayers( layer );

    if( aData )
    {
        job.TolerancePct = aData->TolerancePct;

        const IMPEDANCE_ROW_DATA* row = aData->FindRow( LSET::Name( layer ) );
        const bool                widthLocked = row && row->WidthLocked;
        const bool                gapLocked = row && row->GapLocked;

        // A value the recompute didn't write was typed elsewhere (Board Setup, stock KiCad): keep it
        const bool widthEdited = !widthLocked && job.Width > 0 && ( !row || row->LastWidth != job.Width );
        const bool gapEdited = job.Differential && !gapLocked && job.Gap > 0
                               && ( !row || row->LastGap != job.Gap );

        job.WidthLocked = widthLocked || widthEdited;
        job.GapLocked = gapLocked || gapEdited;
        job.EditedOutside = widthEdited || gapEdited;
    }

    auto it = m_limits.find( { aProfile.m_ProfileName, layer } );

    if( it != m_limits.end() )
    {
        job.MinWidth = it->second.MinWidth;
        job.MinWidthSource = it->second.MinWidthSource;
        job.MinGap = it->second.MinGap;
        job.DefaultGap = it->second.DefaultGap;
    }

    // Rows on layers the board no longer has are only evaluated (and come out INVALID)
    job.Mode = m_impedance->CopperIndex( layer ) >= 0 ? IMPEDANCE_JOB_MODE::SOLVE : IMPEDANCE_JOB_MODE::EVALUATE;

    return job;
}


std::vector<IMPEDANCE_ROW_JOB> IMPEDANCE_RECOMPUTE::PlanJobs( bool aForce, const wxString& aProfile ) const
{
    std::vector<IMPEDANCE_ROW_JOB> jobs;

    for( const TUNING_PROFILE& profile : m_profiles )
    {
        if( !aProfile.IsEmpty() && profile.m_ProfileName != aProfile )
            continue;

        const IMPEDANCE_PROFILE_DATA* data = m_data.Find( profile.m_ProfileName );

        if( !data || !data->Auto )
            continue;

        std::vector<IMPEDANCE_ROW_JOB> profileJobs;
        bool                           needed = aForce || data->StackupFingerprint != m_impedance->GetFingerprint();

        for( const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& entry : profile.m_TrackPropagationEntries )
        {
            IMPEDANCE_ROW_JOB job = makeJob( profile, entry, data );

            if( !needed )
            {
                const IMPEDANCE_ROW_DATA* row = data->FindRow( LSET::Name( entry.GetSignalLayer() ) );

                if( !job.WidthLocked && ( !row || !row->LastWidth ) )
                    needed = true;

                if( job.Differential && !job.GapLocked && ( !row || !row->LastGap ) )
                    needed = true;
            }

            profileJobs.push_back( std::move( job ) );
        }

        if( needed )
            jobs.insert( jobs.end(), profileJobs.begin(), profileJobs.end() );
    }

    return jobs;
}


std::vector<IMPEDANCE_ROW_JOB> IMPEDANCE_RECOMPUTE::PlanEvaluation( const wxString& aProfile ) const
{
    std::vector<IMPEDANCE_ROW_JOB> jobs;

    for( const TUNING_PROFILE& profile : m_profiles )
    {
        if( profile.m_ProfileName != aProfile )
            continue;

        const IMPEDANCE_PROFILE_DATA* data = m_data.Find( profile.m_ProfileName );

        for( const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& entry : profile.m_TrackPropagationEntries )
        {
            IMPEDANCE_ROW_JOB job = makeJob( profile, entry, data );
            job.Mode = IMPEDANCE_JOB_MODE::EVALUATE;
            job.AutoOff = !data || !data->Auto;
            jobs.push_back( std::move( job ) );
        }
    }

    return jobs;
}


void IMPEDANCE_RECOMPUTE::SolveAllAsync( std::vector<IMPEDANCE_ROW_JOB>                           aJobs,
                                         std::function<void( std::vector<IMPEDANCE_ROW_SOLUTION> )> aDone ) const
{
    if( aJobs.empty() )
    {
        if( aDone )
            aDone( {} );

        return;
    }

    struct STATE
    {
        std::shared_ptr<const BOARD_IMPEDANCE>                     Impedance;
        std::vector<IMPEDANCE_ROW_JOB>                             Jobs;
        std::vector<IMPEDANCE_ROW_SOLUTION>                        Solutions;
        std::atomic<size_t>                                        Remaining;
        std::function<void( std::vector<IMPEDANCE_ROW_SOLUTION> )> Done;
    };

    auto state = std::make_shared<STATE>();
    state->Impedance = m_impedance;
    state->Jobs = std::move( aJobs );
    state->Solutions.resize( state->Jobs.size() );
    state->Remaining = state->Jobs.size();
    state->Done = std::move( aDone );

    thread_pool& tp = GetKiCadThreadPool();

    for( size_t i = 0; i < state->Jobs.size(); ++i )
    {
        (void) tp.submit_task(
                [state, i]()
                {
                    state->Solutions[i] = SolveImpedanceRow( *state->Impedance, state->Jobs[i] );

                    if( --state->Remaining == 0 && state->Done )
                        state->Done( std::move( state->Solutions ) );
                } );
    }
}


std::vector<IMPEDANCE_ROW_SOLUTION> IMPEDANCE_RECOMPUTE::SolveAll( const std::vector<IMPEDANCE_ROW_JOB>& aJobs ) const
{
    auto promise = std::make_shared<std::promise<std::vector<IMPEDANCE_ROW_SOLUTION>>>();
    std::future<std::vector<IMPEDANCE_ROW_SOLUTION>> result = promise->get_future();

    SolveAllAsync( aJobs,
                   [promise]( std::vector<IMPEDANCE_ROW_SOLUTION> aSolutions )
                   {
                       promise->set_value( std::move( aSolutions ) );
                   } );

    return result.get();
}


std::vector<IMPEDANCE_CHANGE> IMPEDANCE_RECOMPUTE::Apply( const std::vector<IMPEDANCE_ROW_SOLUTION>& aSolutions,
                                                          const wxString& aFingerprint, TUNING_PROFILES& aProfiles,
                                                          IMPEDANCE_PROJECT_DATA& aData )
{
    std::vector<IMPEDANCE_CHANGE> changes;

    for( const IMPEDANCE_ROW_SOLUTION& s : aSolutions )
    {
        if( s.Mode != IMPEDANCE_JOB_MODE::SOLVE )
            continue;

        IMPEDANCE_PROFILE_DATA* data = aData.Find( s.Profile );

        if( data )
            data->StackupFingerprint = aFingerprint;

        if( s.Status == IMPEDANCE_ROW_STATUS::INVALID )
            continue;

        TUNING_PROFILE& profile = aProfiles.GetTuningProfile( s.Profile );

        if( profile.m_ProfileName != s.Profile )
            continue;

        auto it = profile.m_TrackPropagationEntriesMap.find( s.Layer );
        DELAY_PROFILE_TRACK_PROPAGATION_ENTRY entry;
        bool                                  found = false;

        for( const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& e : profile.m_TrackPropagationEntries )
        {
            if( e.GetSignalLayer() == s.Layer )
            {
                entry = e;
                found = true;
                break;
            }
        }

        if( !found && it != profile.m_TrackPropagationEntriesMap.end() )
        {
            entry = it->second;
            found = true;
        }

        if( !found )
            continue;

        IMPEDANCE_CHANGE change;
        change.Profile = s.Profile;
        change.Layer = s.Layer;
        change.OldWidth = entry.GetWidth();
        change.OldGap = entry.GetDiffPairGap();
        change.NewWidth = s.Width;
        change.NewGap = s.Gap;

        entry.SetWidth( s.Width );
        entry.SetDiffPairGap( s.Gap );
        entry.SetDelay( s.Delay );
        SetProfileRow( profile, entry );

        if( data )
        {
            IMPEDANCE_ROW_DATA& row = data->EnsureRow( LSET::Name( s.Layer ) );

            if( s.WidthSolved )
            {
                row.LastWidth = s.Width;

                if( profile.m_Type != TUNING_PROFILE::PROFILE_TYPE::DIFFERENTIAL )
                    row.LastGap = s.Gap;
            }

            if( s.GapSolved )
                row.LastGap = s.Gap;
        }

        if( change.NewWidth != change.OldWidth || change.NewGap != change.OldGap )
            changes.push_back( change );
    }

    return changes;
}


std::vector<IMPEDANCE_CHANGE> RecomputeImpedanceProfiles( BOARD& aBoard, bool aForce )
{
    PROJECT* project = aBoard.GetProject();

    if( !project )
        return {};

    PROJECT_FILE&           file = project->GetProjectFile();
    IMPEDANCE_PROJECT_DATA& data = file.m_ImpedanceData;

    if( !file.TuningProfileParameters()
        || std::none_of( data.Profiles.begin(), data.Profiles.end(),
                         []( const IMPEDANCE_PROFILE_DATA& aProfile ) { return aProfile.Auto; } ) )
    {
        return {};
    }

    TUNING_PROFILES&   profiles = *file.TuningProfileParameters();
    std::set<wxString> existing;

    for( const TUNING_PROFILE& profile : profiles.GetTuningProfiles() )
        existing.insert( profile.m_ProfileName );

    data.PruneProfiles( existing );

    IMPEDANCE_RECOMPUTE                  recompute( aBoard );
    const std::vector<IMPEDANCE_ROW_JOB> jobs = recompute.PlanJobs( aForce );

    if( jobs.empty() )
        return {};

    std::vector<IMPEDANCE_CHANGE> changes =
            IMPEDANCE_RECOMPUTE::Apply( recompute.SolveAll( jobs ), recompute.Impedance()->GetFingerprint(), profiles,
                                        data );

    if( !changes.empty() )
        aBoard.SynchronizeTuningProfileProperties();

    return changes;
}
