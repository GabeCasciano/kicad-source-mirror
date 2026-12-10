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
#include <pcbnew_utils/board_test_utils.h>

#include <board.h>
#include <board_design_settings.h>
#include <math/util.h>
#include <impedance/board_impedance.h>
#include <impedance/impedance_recompute.h>
#include <project.h>
#include <project/project_file.h>
#include <project/tuning_profiles.h>
#include <settings/settings_manager.h>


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


BOOST_AUTO_TEST_SUITE_END()
