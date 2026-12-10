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


/**
 * Impedance profile recompute (kicad-custom): the row solver (statuses, minimum-width clamp,
 * gap re-solve) and the planner / applier that keep managed tuning profiles on target.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <pcbnew_utils/board_file_utils.h>
#include <pcbnew_utils/board_test_utils.h>

#include <board.h>
#include <board_design_settings.h>
#include <board_stackup_manager/board_stackup.h>
#include <drc/drc_engine.h>
#include <math/util.h>
#include <impedance/board_impedance.h>
#include <impedance/impedance_recompute.h>
#include <pcb_track.h>
#include <project.h>
#include <project/project_file.h>
#include <project/tuning_profiles.h>
#include <settings/settings_manager.h>

#include <wx/filename.h>


namespace
{

IMPEDANCE_ROW_JOB singleJob( PCB_LAYER_ID aLayer, const REFERENCE_LAYERS& aRefs, double aTarget, int aMinWidth )
{
    IMPEDANCE_ROW_JOB job;
    job.Profile = wxS( "SE50" );
    job.Layer = aLayer;
    job.Refs = aRefs;
    job.Target = aTarget;
    job.Mode = IMPEDANCE_JOB_MODE::SOLVE;
    job.MinWidth = aMinWidth;
    job.MinWidthSource = wxS( "board minimum" );
    job.MinGap = 100000;
    return job;
}


IMPEDANCE_ROW_JOB diffJob( int aMinWidth, int aDefaultGap, int aMinGap )
{
    IMPEDANCE_ROW_JOB job = singleJob( F_Cu, { UNDEFINED_LAYER, In1_Cu }, 90.0, aMinWidth );
    job.Profile = wxS( "USB90" );
    job.Differential = true;
    job.DefaultGap = aDefaultGap;
    job.MinGap = aMinGap;
    return job;
}

} // namespace


struct IMPEDANCE_RECOMPUTE_FIXTURE
{
    IMPEDANCE_RECOMPUTE_FIXTURE()
    {
        KI_TEST::LoadBoard( m_settingsManager, wxS( "impedance/jlc06161h_3313" ), m_board );
        m_impedance = std::make_unique<BOARD_IMPEDANCE>( *m_board );
    }

    PROJECT_FILE& projectFile() { return m_board->GetProject()->GetProjectFile(); }

    TUNING_PROFILE& profile( const wxString& aName )
    {
        return projectFile().TuningProfileParameters()->GetTuningProfile( aName );
    }

    const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY* row( const wxString& aProfile, PCB_LAYER_ID aLayer )
    {
        for( const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& entry : profile( aProfile ).m_TrackPropagationEntries )
        {
            if( entry.GetSignalLayer() == aLayer )
                return &entry;
        }

        return nullptr;
    }

    SETTINGS_MANAGER                 m_settingsManager;
    std::unique_ptr<BOARD>           m_board;
    std::unique_ptr<BOARD_IMPEDANCE> m_impedance;
};


namespace
{

const IMPEDANCE_CHANGE* findChange( const std::vector<IMPEDANCE_CHANGE>& aChanges, const wxString& aProfile,
                                    PCB_LAYER_ID aLayer )
{
    for( const IMPEDANCE_CHANGE& change : aChanges )
    {
        if( change.Profile == aProfile && change.Layer == aLayer )
            return &change;
    }

    return nullptr;
}


const IMPEDANCE_ROW_SOLUTION* findSolution( const std::vector<IMPEDANCE_ROW_SOLUTION>& aSolutions,
                                            PCB_LAYER_ID aLayer )
{
    for( const IMPEDANCE_ROW_SOLUTION& s : aSolutions )
    {
        if( s.Layer == aLayer )
            return &s;
    }

    return nullptr;
}


PCB_TRACK* sig50Track( BOARD& aBoard )
{
    for( PCB_TRACK* track : aBoard.Tracks() )
    {
        if( track->GetNetname() == wxS( "SIG50" ) && track->GetLayer() == F_Cu )
            return track;
    }

    return nullptr;
}

} // namespace


BOOST_FIXTURE_TEST_SUITE( ImpedanceRecompute, IMPEDANCE_RECOMPUTE_FIXTURE )


BOOST_AUTO_TEST_CASE( SolvesSingle )
{
    const IMPEDANCE_ROW_SOLUTION s =
            SolveImpedanceRow( *m_impedance, singleJob( F_Cu, { UNDEFINED_LAYER, In1_Cu }, 50.0, 100000 ) );

    BOOST_CHECK( s.Status == IMPEDANCE_ROW_STATUS::OK );
    BOOST_CHECK_CLOSE( (double) s.Width, 150876.0, 4.0 );
    BOOST_REQUIRE( s.Impedance.has_value() );
    BOOST_CHECK_CLOSE( *s.Impedance, 50.0, 0.1 );

    const LINE_IMPEDANCE at = m_impedance->Analyse( F_Cu, s.Width, {}, { UNDEFINED_LAYER, In1_Cu } );
    BOOST_CHECK_EQUAL( s.Delay, KiROUND( at.delay_ps_per_mm * 1e6 ) );
    BOOST_CHECK( s.Delay > 0 );
    BOOST_CHECK( s.Mode == IMPEDANCE_JOB_MODE::SOLVE );
    BOOST_CHECK_EQUAL( s.Layer, F_Cu );
}


BOOST_AUTO_TEST_CASE( ClampsToMinimum )
{
    const IMPEDANCE_ROW_SOLUTION s =
            SolveImpedanceRow( *m_impedance, singleJob( F_Cu, { UNDEFINED_LAYER, In1_Cu }, 50.0, 200000 ) );

    BOOST_CHECK_EQUAL( s.Width, 200000 );
    BOOST_CHECK( s.Status == IMPEDANCE_ROW_STATUS::CANT_MEET );
    BOOST_REQUIRE( s.Impedance.has_value() );
    BOOST_CHECK( *s.Impedance < 45.0 );
    BOOST_REQUIRE( s.NeededWidth.has_value() );
    BOOST_CHECK_CLOSE( (double) *s.NeededWidth, 150876.0, 4.0 );
    BOOST_CHECK_MESSAGE( s.Message.Contains( wxS( "0.200 mm" ) ), s.Message );
}


BOOST_AUTO_TEST_CASE( AtMinimumWithinTolerance )
{
    const IMPEDANCE_ROW_SOLUTION s =
            SolveImpedanceRow( *m_impedance, singleJob( F_Cu, { UNDEFINED_LAYER, In1_Cu }, 50.0, 160000 ) );

    BOOST_CHECK_EQUAL( s.Width, 160000 );
    BOOST_CHECK( s.Status == IMPEDANCE_ROW_STATUS::AT_MINIMUM );
    BOOST_REQUIRE( s.Impedance.has_value() );
    BOOST_CHECK_CLOSE( *s.Impedance, 50.0, 10.0 );
}


BOOST_AUTO_TEST_CASE( DiffGapHeldWidthSolved )
{
    const IMPEDANCE_ROW_SOLUTION s = SolveImpedanceRow( *m_impedance, diffJob( 90000, 152400, 100000 ) );

    BOOST_CHECK( s.Status == IMPEDANCE_ROW_STATUS::OK );
    BOOST_CHECK_EQUAL( s.Gap, 152400 );
    BOOST_CHECK_CLOSE( (double) s.Width, 135636.0, 4.0 );
    BOOST_REQUIRE( s.Impedance.has_value() );
    BOOST_CHECK_CLOSE( *s.Impedance, 90.0, 0.1 );
}


BOOST_AUTO_TEST_CASE( DiffGapClampedToMinClearance )
{
    const IMPEDANCE_ROW_SOLUTION s = SolveImpedanceRow( *m_impedance, diffJob( 90000, 152400, 200000 ) );

    BOOST_CHECK( s.Status == IMPEDANCE_ROW_STATUS::OK );
    BOOST_CHECK_EQUAL( s.Gap, 200000 );
    BOOST_REQUIRE( s.Impedance.has_value() );
    BOOST_CHECK_CLOSE( *s.Impedance, 90.0, 0.1 );
    BOOST_CHECK( s.Width > 135636 );
}


BOOST_AUTO_TEST_CASE( DiffWidthClampResolvesGap )
{
    const IMPEDANCE_ROW_SOLUTION s = SolveImpedanceRow( *m_impedance, diffJob( 150000, 152400, 100000 ) );

    BOOST_CHECK_EQUAL( s.Width, 150000 );
    BOOST_CHECK( s.Gap > 152400 );
    BOOST_REQUIRE( s.Impedance.has_value() );
    BOOST_CHECK_CLOSE( *s.Impedance, 90.0, 0.1 );
    BOOST_CHECK( s.Status == IMPEDANCE_ROW_STATUS::AT_MINIMUM );
}


BOOST_AUTO_TEST_CASE( DiffWidthLockedGapSolved )
{
    IMPEDANCE_ROW_JOB job = diffJob( 90000, 152400, 100000 );
    job.Width = 135636;
    job.WidthLocked = true;

    const IMPEDANCE_ROW_SOLUTION s = SolveImpedanceRow( *m_impedance, job );

    BOOST_CHECK_EQUAL( s.Width, 135636 );
    BOOST_CHECK_CLOSE( (double) s.Gap, 152400.0, 10.0 );
    BOOST_REQUIRE( s.Impedance.has_value() );
    BOOST_CHECK_CLOSE( *s.Impedance, 90.0, 0.1 );
    BOOST_CHECK( s.Status == IMPEDANCE_ROW_STATUS::OK );
}


BOOST_AUTO_TEST_CASE( BothLockedOnlyEvaluates )
{
    IMPEDANCE_ROW_JOB job = diffJob( 90000, 152400, 100000 );
    job.Width = 200000;
    job.Gap = 152400;
    job.WidthLocked = true;
    job.GapLocked = true;

    const IMPEDANCE_ROW_SOLUTION s = SolveImpedanceRow( *m_impedance, job );

    BOOST_CHECK_EQUAL( s.Width, 200000 );
    BOOST_CHECK_EQUAL( s.Gap, 152400 );
    BOOST_REQUIRE( s.Impedance.has_value() );
    BOOST_CHECK( *s.Impedance < 81.0 );
    BOOST_CHECK( s.Status == IMPEDANCE_ROW_STATUS::OUT_OF_TOLERANCE );
}


BOOST_AUTO_TEST_CASE( AutoOffIsStale )
{
    IMPEDANCE_ROW_JOB job = singleJob( F_Cu, { UNDEFINED_LAYER, In1_Cu }, 50.0, 100000 );
    job.Mode = IMPEDANCE_JOB_MODE::EVALUATE;
    job.AutoOff = true;
    job.Width = 200000;

    IMPEDANCE_ROW_SOLUTION s = SolveImpedanceRow( *m_impedance, job );
    BOOST_CHECK( s.Status == IMPEDANCE_ROW_STATUS::STALE );
    BOOST_CHECK_EQUAL( s.Width, 200000 );

    job.Width = 150876;
    s = SolveImpedanceRow( *m_impedance, job );
    BOOST_CHECK( s.Status == IMPEDANCE_ROW_STATUS::OK );
}


BOOST_AUTO_TEST_CASE( EditedOutsideFlag )
{
    IMPEDANCE_ROW_JOB job = singleJob( F_Cu, { UNDEFINED_LAYER, In1_Cu }, 50.0, 100000 );
    job.Width = 150876;
    job.WidthLocked = true;
    job.EditedOutside = true;

    const IMPEDANCE_ROW_SOLUTION s = SolveImpedanceRow( *m_impedance, job );
    BOOST_CHECK( s.Status == IMPEDANCE_ROW_STATUS::EDITED_OUTSIDE );
    BOOST_CHECK_EQUAL( s.Width, 150876 );
}


BOOST_AUTO_TEST_CASE( ZeroTargetIsInvalid )
{
    IMPEDANCE_ROW_JOB job = singleJob( F_Cu, { UNDEFINED_LAYER, In1_Cu }, 0.0, 100000 );
    job.Width = 123000;

    const IMPEDANCE_ROW_SOLUTION s = SolveImpedanceRow( *m_impedance, job );
    BOOST_CHECK( s.Status == IMPEDANCE_ROW_STATUS::INVALID );
    BOOST_CHECK_EQUAL( s.Width, 123000 );
    BOOST_CHECK_MESSAGE( s.Message.Lower().Contains( wxS( "target" ) ), s.Message );

    // References that can't be used
    IMPEDANCE_ROW_JOB noRefs = singleJob( In2_Cu, { UNDEFINED_LAYER, UNDEFINED_LAYER }, 50.0, 100000 );
    noRefs.Width = 99000;
    const IMPEDANCE_ROW_SOLUTION n = SolveImpedanceRow( *m_impedance, noRefs );
    BOOST_CHECK( n.Status == IMPEDANCE_ROW_STATUS::INVALID );
    BOOST_CHECK_EQUAL( n.Width, 99000 );
}


BOOST_AUTO_TEST_CASE( RecomputeSolvesUnlockedRows )
{
    IMPEDANCE_PROJECT_DATA& data = projectFile().m_ImpedanceData;
    data.Ensure( wxS( "SE50" ), true );
    data.Ensure( wxS( "USB90" ), true );

    const std::vector<IMPEDANCE_CHANGE> changes = RecomputeImpedanceProfiles( *m_board );

    BOOST_REQUIRE( row( wxS( "SE50" ), F_Cu ) && row( wxS( "SE50" ), In2_Cu ) );
    const int wF = row( wxS( "SE50" ), F_Cu )->GetWidth();
    const int wIn2 = row( wxS( "SE50" ), In2_Cu )->GetWidth();

    BOOST_CHECK_CLOSE( (double) wF, 150876.0, 4.0 );
    BOOST_CHECK_CLOSE( (double) wIn2, 141986.0, 4.0 );
    BOOST_CHECK( row( wxS( "SE50" ), F_Cu )->GetDelay( true ) > 0 );
    BOOST_CHECK( row( wxS( "SE50" ), In2_Cu )->GetDelay( true ) > 0 );
    BOOST_CHECK_EQUAL( profile( wxS( "SE50" ) ).m_TrackPropagationEntriesMap[F_Cu].GetWidth(), wF );

    const IMPEDANCE_PROFILE_DATA* se50 = data.Find( wxS( "SE50" ) );
    BOOST_REQUIRE( se50 );
    BOOST_REQUIRE( se50->FindRow( wxS( "F.Cu" ) ) && se50->FindRow( wxS( "In2.Cu" ) ) );
    BOOST_CHECK( se50->FindRow( wxS( "F.Cu" ) )->LastWidth == std::optional<int>( wF ) );
    BOOST_CHECK( se50->FindRow( wxS( "In2.Cu" ) )->LastWidth == std::optional<int>( wIn2 ) );
    BOOST_CHECK_EQUAL( se50->StackupFingerprint, IMPEDANCE_RECOMPUTE( *m_board ).Impedance()->GetFingerprint() );

    const IMPEDANCE_CHANGE* cF = findChange( changes, wxS( "SE50" ), F_Cu );
    const IMPEDANCE_CHANGE* cIn2 = findChange( changes, wxS( "SE50" ), In2_Cu );
    BOOST_REQUIRE( cF && cIn2 );
    BOOST_CHECK_EQUAL( cF->OldWidth, 0 );
    BOOST_CHECK_EQUAL( cF->NewWidth, wF );
    BOOST_CHECK_EQUAL( cIn2->NewWidth, wIn2 );

    BOOST_REQUIRE( row( wxS( "USB90" ), F_Cu ) );
    BOOST_CHECK_EQUAL( row( wxS( "USB90" ), F_Cu )->GetDiffPairGap(), 152400 );
    BOOST_CHECK_CLOSE( (double) row( wxS( "USB90" ), F_Cu )->GetWidth(), 135636.0, 4.0 );
}


BOOST_AUTO_TEST_CASE( SecondRunIsNoOp )
{
    projectFile().m_ImpedanceData.Ensure( wxS( "SE50" ), true );
    projectFile().m_ImpedanceData.Ensure( wxS( "USB90" ), true );

    BOOST_REQUIRE( !RecomputeImpedanceProfiles( *m_board ).empty() );
    BOOST_CHECK( IMPEDANCE_RECOMPUTE( *m_board ).PlanJobs( false ).empty() );
    BOOST_CHECK( RecomputeImpedanceProfiles( *m_board ).empty() );
}


BOOST_AUTO_TEST_CASE( StackupChangeTriggersRecompute )
{
    projectFile().m_ImpedanceData.Ensure( wxS( "SE50" ), true );
    RecomputeImpedanceProfiles( *m_board );

    BOARD_STACKUP& stackup = m_board->GetDesignSettings().GetStackupDescriptor();

    for( BOARD_STACKUP_ITEM* item : stackup.GetList() )
    {
        if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC && item->GetDielectricLayerId() == 1 )
            item->SetThickness( 120000 );
    }

    const std::vector<IMPEDANCE_CHANGE> changes = RecomputeImpedanceProfiles( *m_board );

    BOOST_REQUIRE_EQUAL( changes.size(), 1u );
    BOOST_CHECK_EQUAL( changes[0].Profile, wxS( "SE50" ) );
    BOOST_CHECK_EQUAL( changes[0].Layer, F_Cu );
    BOOST_CHECK( changes[0].NewWidth > changes[0].OldWidth );
}


BOOST_AUTO_TEST_CASE( IrrelevantEditNoRecompute )
{
    projectFile().m_ImpedanceData.Ensure( wxS( "SE50" ), true );
    RecomputeImpedanceProfiles( *m_board );

    for( BOARD_STACKUP_ITEM* item : m_board->GetDesignSettings().GetStackupDescriptor().GetList() )
    {
        if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC )
            item->SetColor( wxS( "Blue" ) );
    }

    BOOST_CHECK( IMPEDANCE_RECOMPUTE( *m_board ).PlanJobs( false ).empty() );
}


// Board Setup can raise the minimum width, which the stackup fingerprint doesn't cover: the frame
// re-plans with aForce after Board Setup OK, and the forced run applies the new minimum
BOOST_AUTO_TEST_CASE( MinimumChangeNeedsForcedRecompute )
{
    projectFile().m_ImpedanceData.Ensure( wxS( "SE50" ), true );
    RecomputeImpedanceProfiles( *m_board );

    m_board->GetDesignSettings().m_TrackMinWidth = 200000;

    BOOST_CHECK( RecomputeImpedanceProfiles( *m_board ).empty() );
    BOOST_CHECK( !RecomputeImpedanceProfiles( *m_board, true ).empty() );
    BOOST_CHECK_EQUAL( row( wxS( "SE50" ), F_Cu )->GetWidth(), 200000 );
}


BOOST_AUTO_TEST_CASE( CustomRuleMinimum )
{
    BOARD_DESIGN_SETTINGS& bds = m_board->GetDesignSettings();
    bds.m_DRCEngine->InitEngine( wxFileName( KI_TEST::GetPcbnewTestDataDir() + "impedance/min_width_rule.kicad_dru" ) );

    const IMPEDANCE_ROW_LIMITS f = GetImpedanceRowLimits( *m_board, wxS( "SE50" ), F_Cu );
    BOOST_CHECK_EQUAL( f.MinWidth, 180000 );
    BOOST_CHECK_EQUAL( f.MinWidthSource, wxS( "hs_min" ) );

    const IMPEDANCE_ROW_LIMITS in2 = GetImpedanceRowLimits( *m_board, wxS( "SE50" ), In2_Cu );
    BOOST_CHECK_EQUAL( in2.MinWidth, bds.m_TrackMinWidth );
    BOOST_CHECK_EQUAL( in2.MinWidthSource, wxS( "board minimum" ) );

    projectFile().m_ImpedanceData.Ensure( wxS( "SE50" ), true );
    RecomputeImpedanceProfiles( *m_board );
    BOOST_CHECK_EQUAL( row( wxS( "SE50" ), F_Cu )->GetWidth(), 180000 );

    IMPEDANCE_RECOMPUTE                       recompute( *m_board );
    const std::vector<IMPEDANCE_ROW_SOLUTION> solutions = recompute.SolveAll( recompute.PlanJobs( true, wxS( "SE50" ) ) );
    const IMPEDANCE_ROW_SOLUTION*             s = findSolution( solutions, F_Cu );
    BOOST_REQUIRE( s );
    BOOST_CHECK( s->Status == IMPEDANCE_ROW_STATUS::CANT_MEET || s->Status == IMPEDANCE_ROW_STATUS::AT_MINIMUM );
    BOOST_CHECK_EQUAL( s->Width, 180000 );
}


BOOST_AUTO_TEST_CASE( OwnImplicitRuleNotCircular )
{
    BOARD_DESIGN_SETTINGS& bds = m_board->GetDesignSettings();

    projectFile().m_ImpedanceData.Ensure( wxS( "SE50" ), true );
    RecomputeImpedanceProfiles( *m_board );
    BOOST_REQUIRE( row( wxS( "SE50" ), F_Cu )->GetWidth() > bds.m_TrackMinWidth );

    bds.m_DRCEngine->InitEngine( wxFileName() );

    BOOST_CHECK_EQUAL( GetImpedanceRowLimits( *m_board, wxS( "SE50" ), F_Cu ).MinWidth, bds.m_TrackMinWidth );
}


BOOST_AUTO_TEST_CASE( EditedOutsideKeptAsLocked )
{
    IMPEDANCE_PROFILE_DATA& se50 = projectFile().m_ImpedanceData.Ensure( wxS( "SE50" ), true );
    se50.EnsureRow( wxS( "F.Cu" ) ).LastWidth = 150000;
    se50.EnsureRow( wxS( "F.Cu" ) ).LastGap = 0;

    DELAY_PROFILE_TRACK_PROPAGATION_ENTRY entry = *row( wxS( "SE50" ), F_Cu );
    entry.SetWidth( 160000 );
    SetProfileRow( profile( wxS( "SE50" ) ), entry );

    RecomputeImpedanceProfiles( *m_board, true );
    BOOST_CHECK_EQUAL( row( wxS( "SE50" ), F_Cu )->GetWidth(), 160000 );

    IMPEDANCE_RECOMPUTE                       recompute( *m_board );
    const std::vector<IMPEDANCE_ROW_SOLUTION> solutions = recompute.SolveAll( recompute.PlanJobs( true, wxS( "SE50" ) ) );
    const IMPEDANCE_ROW_SOLUTION*             s = findSolution( solutions, F_Cu );
    BOOST_REQUIRE( s );
    BOOST_CHECK( s->Status >= IMPEDANCE_ROW_STATUS::EDITED_OUTSIDE );

    // Still edited outside on the next run: the recompute doesn't adopt the typed value
    RecomputeImpedanceProfiles( *m_board, true );
    BOOST_CHECK_EQUAL( row( wxS( "SE50" ), F_Cu )->GetWidth(), 160000 );
}


BOOST_AUTO_TEST_CASE( UnmanagedProfilesUntouched )
{
    const std::vector<TUNING_PROFILE> before = projectFile().TuningProfileParameters()->GetTuningProfiles();

    BOOST_CHECK( RecomputeImpedanceProfiles( *m_board, true ).empty() );
    BOOST_CHECK( projectFile().TuningProfileParameters()->GetTuningProfiles() == before );
    BOOST_CHECK( projectFile().m_ImpedanceData.IsEmpty() );
    BOOST_CHECK( IMPEDANCE_RECOMPUTE( *m_board ).PlanJobs( true ).empty() );
}


BOOST_AUTO_TEST_CASE( AutoOffNeverChanged )
{
    projectFile().m_ImpedanceData.Ensure( wxS( "SE50" ), false );

    DELAY_PROFILE_TRACK_PROPAGATION_ENTRY entry = *row( wxS( "SE50" ), F_Cu );
    entry.SetWidth( 200000 );
    SetProfileRow( profile( wxS( "SE50" ) ), entry );

    const std::vector<TUNING_PROFILE> before = projectFile().TuningProfileParameters()->GetTuningProfiles();

    BOOST_CHECK( RecomputeImpedanceProfiles( *m_board, true ).empty() );
    BOOST_CHECK( projectFile().TuningProfileParameters()->GetTuningProfiles() == before );

    IMPEDANCE_RECOMPUTE recompute( *m_board );
    BOOST_CHECK( recompute.PlanJobs( true ).empty() );

    const std::vector<IMPEDANCE_ROW_SOLUTION> solutions = recompute.SolveAll( recompute.PlanEvaluation( wxS( "SE50" ) ) );
    const IMPEDANCE_ROW_SOLUTION*             s = findSolution( solutions, F_Cu );
    BOOST_REQUIRE( s );
    BOOST_CHECK( s->Status == IMPEDANCE_ROW_STATUS::STALE );
}


BOOST_AUTO_TEST_CASE( OrphanEntryPruned )
{
    IMPEDANCE_PROJECT_DATA& data = projectFile().m_ImpedanceData;
    data.Ensure( wxS( "Gone" ), true );
    data.Ensure( wxS( "SE50" ), true );

    RecomputeImpedanceProfiles( *m_board );
    BOOST_CHECK( data.Find( wxS( "Gone" ) ) == nullptr );
    BOOST_CHECK( data.Find( wxS( "SE50" ) ) != nullptr );

    // Stock KiCad renames the profile: no rename hook runs
    TUNING_PROFILES&            profiles = *projectFile().TuningProfileParameters();
    std::vector<TUNING_PROFILE> renamed = profiles.GetTuningProfiles();

    for( TUNING_PROFILE& p : renamed )
    {
        if( p.m_ProfileName == wxS( "SE50" ) )
            p.m_ProfileName = wxS( "SE51" );
    }

    profiles.ClearTuningProfiles();

    for( TUNING_PROFILE& p : renamed )
        profiles.AddTuningProfile( TUNING_PROFILE( p ) );

    const TUNING_PROFILE se51 = profile( wxS( "SE51" ) );

    RecomputeImpedanceProfiles( *m_board, true );

    BOOST_CHECK( data.Find( wxS( "SE50" ) ) == nullptr );
    BOOST_CHECK( data.Find( wxS( "SE51" ) ) == nullptr );
    BOOST_CHECK( profile( wxS( "SE51" ) ) == se51 );
}


BOOST_AUTO_TEST_CASE( RowOnRemovedLayerIsInvalid )
{
    DELAY_PROFILE_TRACK_PROPAGATION_ENTRY in4;
    in4.SetSignalLayer( In4_Cu );
    in4.SetTopReferenceLayer( In3_Cu );
    in4.SetBottomReferenceLayer( B_Cu );
    in4.SetWidth( 111000 );
    SetProfileRow( profile( wxS( "SE50" ) ), in4 );
    projectFile().m_ImpedanceData.Ensure( wxS( "SE50" ), true );

    BOARD_DESIGN_SETTINGS& bds = m_board->GetDesignSettings();
    m_board->SetCopperLayerCount( 4 );
    bds.GetStackupDescriptor().BuildDefaultStackupList( &bds, 4 );

    BOOST_CHECK_NO_THROW( RecomputeImpedanceProfiles( *m_board, true ) );

    BOOST_REQUIRE( row( wxS( "SE50" ), In4_Cu ) );
    BOOST_CHECK( *row( wxS( "SE50" ), In4_Cu ) == in4 );

    IMPEDANCE_RECOMPUTE                       recompute( *m_board );
    const std::vector<IMPEDANCE_ROW_SOLUTION> solutions = recompute.SolveAll( recompute.PlanJobs( true, wxS( "SE50" ) ) );
    const IMPEDANCE_ROW_SOLUTION*             s = findSolution( solutions, In4_Cu );
    BOOST_REQUIRE( s );
    BOOST_CHECK( s->Status == IMPEDANCE_ROW_STATUS::INVALID );
}


BOOST_AUTO_TEST_CASE( ComputedProfileDrivesImplicitRules )
{
    BOARD_DESIGN_SETTINGS& bds = m_board->GetDesignSettings();

    projectFile().m_ImpedanceData.Ensure( wxS( "SE50" ), true );
    RecomputeImpedanceProfiles( *m_board );
    bds.m_DRCEngine->InitEngine( wxFileName() );

    const int width = row( wxS( "SE50" ), F_Cu )->GetWidth();
    PCB_TRACK* track = sig50Track( *m_board );
    BOOST_REQUIRE( track );

    DRC_CONSTRAINT c = bds.m_DRCEngine->EvalRules( TRACK_WIDTH_CONSTRAINT, track, nullptr, F_Cu );
    BOOST_CHECK_EQUAL( c.GetValue().Min(), width );
    BOOST_CHECK_EQUAL( c.GetValue().Opt(), width );
    BOOST_CHECK_EQUAL( c.GetValue().Max(), width );

    // The same width typed in by hand gives the same rule
    KI_TEST::LoadBoard( m_settingsManager, wxS( "impedance/jlc06161h_3313" ), m_board );
    DELAY_PROFILE_TRACK_PROPAGATION_ENTRY entry = *row( wxS( "SE50" ), F_Cu );
    entry.SetWidth( width );
    SetProfileRow( profile( wxS( "SE50" ) ), entry );
    m_board->GetDesignSettings().m_DRCEngine->InitEngine( wxFileName() );

    track = sig50Track( *m_board );
    BOOST_REQUIRE( track );
    DRC_CONSTRAINT h = m_board->GetDesignSettings().m_DRCEngine->EvalRules( TRACK_WIDTH_CONSTRAINT, track, nullptr, F_Cu );
    BOOST_CHECK_EQUAL( h.GetValue().Min(), c.GetValue().Min() );
    BOOST_CHECK_EQUAL( h.GetValue().Opt(), c.GetValue().Opt() );
    BOOST_CHECK_EQUAL( h.GetValue().Max(), c.GetValue().Max() );
}


BOOST_AUTO_TEST_SUITE_END()
