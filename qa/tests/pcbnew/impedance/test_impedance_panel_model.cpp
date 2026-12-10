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
 * @file test_impedance_panel_model.cpp
 * kicad-custom impedance profiles: the panel's model (profile edits, locks, views, banner).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <pcbnew_utils/board_test_utils.h>

#include <algorithm>

#include <board.h>
#include <board_design_settings.h>
#include <board_stackup_manager/board_stackup.h>
#include <impedance/impedance_panel_model.h>
#include <impedance/impedance_recompute.h>
#include <project.h>
#include <project/impedance_settings.h>
#include <project/project_file.h>
#include <project/tuning_profiles.h>
#include <settings/settings_manager.h>


struct IMPEDANCE_PANEL_MODEL_FIXTURE
{
    IMPEDANCE_PANEL_MODEL_FIXTURE()
    {
        KI_TEST::LoadBoard( m_settingsManager, wxS( "impedance/jlc06161h_3313" ), m_board );
    }

    PROJECT_FILE&           projectFile() { return m_board->GetProject()->GetProjectFile(); }
    IMPEDANCE_PROJECT_DATA& data() { return projectFile().m_ImpedanceData; }

    const TUNING_PROFILE* profile( const wxString& aName )
    {
        for( const TUNING_PROFILE& p : projectFile().TuningProfileParameters()->GetTuningProfiles() )
        {
            if( p.m_ProfileName == aName )
                return &p;
        }

        return nullptr;
    }

    const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY* entry( const wxString& aProfile, PCB_LAYER_ID aLayer )
    {
        if( const TUNING_PROFILE* p = profile( aProfile ) )
        {
            for( const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& e : p->m_TrackPropagationEntries )
            {
                if( e.GetSignalLayer() == aLayer )
                    return &e;
            }
        }

        return nullptr;
    }

    SETTINGS_MANAGER       m_settingsManager;
    std::unique_ptr<BOARD> m_board;
};


namespace
{

IMPEDANCE_ROW_SOLUTION solution( const wxString& aProfile, PCB_LAYER_ID aLayer, IMPEDANCE_ROW_STATUS aStatus )
{
    IMPEDANCE_ROW_SOLUTION s;
    s.Profile = aProfile;
    s.Layer = aLayer;
    s.Status = aStatus;
    s.Impedance = 50.0;
    s.Delay = 6000000;
    s.Message = wxS( "detail" );
    return s;
}


const IMPEDANCE_ROW_VIEW* findRow( const IMPEDANCE_PROFILE_VIEW& aView, PCB_LAYER_ID aLayer )
{
    for( const IMPEDANCE_ROW_VIEW& row : aView.Rows )
    {
        if( row.Layer == aLayer )
            return &row;
    }

    return nullptr;
}

} // namespace


BOOST_FIXTURE_TEST_SUITE( ImpedancePanelModel, IMPEDANCE_PANEL_MODEL_FIXTURE )


BOOST_AUTO_TEST_CASE( AddProfileCreatesManagedAutoProfile )
{
    IMPEDANCE_PANEL_MODEL model( *m_board );

    BOOST_CHECK( model.AddProfile( wxS( "HS50" ), TUNING_PROFILE::PROFILE_TYPE::SINGLE, 50.0 ) );

    const TUNING_PROFILE* p = profile( wxS( "HS50" ) );
    BOOST_REQUIRE( p );
    BOOST_CHECK_EQUAL( p->m_TrackPropagationEntries.size(), 6 );
    BOOST_CHECK_EQUAL( p->m_TrackPropagationEntriesMap.size(), 6 );
    BOOST_CHECK_CLOSE( p->m_TargetImpedance, 50.0, 1e-9 );
    BOOST_CHECK( p->m_Type == TUNING_PROFILE::PROFILE_TYPE::SINGLE );

    BOOST_REQUIRE( entry( wxS( "HS50" ), F_Cu ) );
    BOOST_CHECK( entry( wxS( "HS50" ), F_Cu )->GetTopReferenceLayer() == UNDEFINED_LAYER );
    BOOST_CHECK( entry( wxS( "HS50" ), F_Cu )->GetBottomReferenceLayer() == In1_Cu );
    BOOST_REQUIRE( entry( wxS( "HS50" ), B_Cu ) );
    BOOST_CHECK( entry( wxS( "HS50" ), B_Cu )->GetTopReferenceLayer() == In4_Cu );
    BOOST_CHECK( entry( wxS( "HS50" ), B_Cu )->GetBottomReferenceLayer() == UNDEFINED_LAYER );
    BOOST_CHECK_EQUAL( entry( wxS( "HS50" ), B_Cu )->GetWidth(), 0 );

    const IMPEDANCE_PROFILE_DATA* d = data().Find( wxS( "HS50" ) );
    BOOST_REQUIRE( d );
    BOOST_CHECK( d->Auto );
    BOOST_CHECK_CLOSE( d->TolerancePct, 10.0, 1e-9 );

    BOOST_CHECK( !model.AddProfile( wxS( "HS50" ), TUNING_PROFILE::PROFILE_TYPE::SINGLE, 50.0 ) );
    BOOST_CHECK( !model.AddProfile( wxS( "  " ), TUNING_PROFILE::PROFILE_TYPE::SINGLE, 50.0 ) );

    const std::vector<wxString> names = model.ProfileNames();
    BOOST_CHECK( std::find( names.begin(), names.end(), wxS( "HS50" ) ) != names.end() );
}


BOOST_AUTO_TEST_CASE( TypingWidthLocks )
{
    IMPEDANCE_PANEL_MODEL model( *m_board );

    // An edit makes a stock profile managed, with Auto off: its values stay as they are
    BOOST_CHECK( !model.SetWidth( wxS( "SE50" ), F_Cu, 200000 ) );

    BOOST_REQUIRE( entry( wxS( "SE50" ), F_Cu ) );
    BOOST_CHECK_EQUAL( entry( wxS( "SE50" ), F_Cu )->GetWidth(), 200000 );
    BOOST_CHECK_EQUAL( profile( wxS( "SE50" ) )->m_TrackPropagationEntriesMap.at( F_Cu ).GetWidth(), 200000 );

    IMPEDANCE_PROFILE_DATA* d = data().Find( wxS( "SE50" ) );
    BOOST_REQUIRE( d );
    BOOST_CHECK( !d->Auto );
    BOOST_REQUIRE( d->FindRow( wxS( "F.Cu" ) ) );
    BOOST_CHECK( d->FindRow( wxS( "F.Cu" ) )->WidthLocked );

    BOOST_CHECK( !model.Unlock( wxS( "SE50" ), F_Cu, true ) );     // Auto off: nothing to solve
    BOOST_CHECK( !d->FindRow( wxS( "F.Cu" ) )->WidthLocked );

    // With Auto on, unlocking hands the value back to the solver
    BOOST_CHECK( model.SetAuto( wxS( "SE50" ), true ) );
    BOOST_CHECK( model.SetWidth( wxS( "SE50" ), F_Cu, 210000 ) );
    BOOST_CHECK( d->FindRow( wxS( "F.Cu" ) )->WidthLocked );
    BOOST_CHECK( model.Unlock( wxS( "SE50" ), F_Cu, true ) );
    BOOST_CHECK( !d->FindRow( wxS( "F.Cu" ) )->WidthLocked );
    BOOST_CHECK( d->FindRow( wxS( "F.Cu" ) )->LastWidth == std::optional<int>( 210000 ) );
}


BOOST_AUTO_TEST_CASE( DuplicateCopiesRows )
{
    IMPEDANCE_PROFILE_DATA& source = data().Ensure( wxS( "SE50" ), true );
    source.StackupFingerprint = wxS( "fnv1a64:0123456789abcdef" );
    source.TolerancePct = 7.0;

    IMPEDANCE_ROW_DATA& row = source.EnsureRow( wxS( "F.Cu" ) );
    row.WidthLocked = true;
    row.LastWidth = 150000;

    IMPEDANCE_PANEL_MODEL model( *m_board );
    model.DuplicateProfile( wxS( "SE50" ), wxS( "SE50 copy" ) );

    const TUNING_PROFILE* original = profile( wxS( "SE50" ) );
    const TUNING_PROFILE* copy = profile( wxS( "SE50 copy" ) );
    BOOST_REQUIRE( original && copy );
    BOOST_CHECK( copy->m_TrackPropagationEntries == original->m_TrackPropagationEntries );
    BOOST_CHECK_EQUAL( copy->m_TrackPropagationEntriesMap.size(), original->m_TrackPropagationEntries.size() );
    BOOST_CHECK_CLOSE( copy->m_TargetImpedance, original->m_TargetImpedance, 1e-9 );

    const IMPEDANCE_PROFILE_DATA* d = data().Find( wxS( "SE50 copy" ) );
    BOOST_REQUIRE( d );
    BOOST_CHECK( d->StackupFingerprint.IsEmpty() );
    BOOST_CHECK_CLOSE( d->TolerancePct, 7.0, 1e-9 );
    BOOST_REQUIRE( d->FindRow( wxS( "F.Cu" ) ) );
    BOOST_CHECK( d->FindRow( wxS( "F.Cu" ) )->WidthLocked );
    BOOST_CHECK( !d->FindRow( wxS( "F.Cu" ) )->LastWidth.has_value() );

    BOOST_CHECK( !model.DuplicateProfile( wxS( "SE50" ), wxS( "SE50 copy" ) ) );   // name taken
    BOOST_CHECK( !model.DuplicateProfile( wxS( "Nope" ), wxS( "Other" ) ) );       // no source
}


BOOST_AUTO_TEST_CASE( DeleteRefusedWhileLinked )
{
    IMPEDANCE_PANEL_MODEL model( *m_board );

    BOOST_CHECK( !model.DeleteProfile( wxS( "SE50" ) ) );
    BOOST_CHECK( profile( wxS( "SE50" ) ) );

    BOOST_REQUIRE( model.AddProfile( wxS( "Tmp" ), TUNING_PROFILE::PROFILE_TYPE::SINGLE, 40.0 ) );
    BOOST_REQUIRE( data().Find( wxS( "Tmp" ) ) );

    BOOST_CHECK( model.DeleteProfile( wxS( "Tmp" ) ) );
    BOOST_CHECK( !profile( wxS( "Tmp" ) ) );
    BOOST_CHECK( !data().Find( wxS( "Tmp" ) ) );
    BOOST_CHECK( profile( wxS( "SE50" ) ) );
    BOOST_CHECK( profile( wxS( "USB90" ) ) );
}


BOOST_AUTO_TEST_CASE( SetAutoAdoptsCurrentValues )
{
    TUNING_PROFILE& se50 = projectFile().TuningProfileParameters()->GetTuningProfile( wxS( "SE50" ) );

    for( DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& e : se50.m_TrackPropagationEntries )
    {
        if( e.GetSignalLayer() == F_Cu )
            e.SetWidth( 160000 );
    }

    IMPEDANCE_PANEL_MODEL model( *m_board );
    BOOST_CHECK( model.SetAuto( wxS( "SE50" ), true ) );

    const IMPEDANCE_PROFILE_DATA* d = data().Find( wxS( "SE50" ) );
    BOOST_REQUIRE( d );
    BOOST_CHECK( d->Auto );
    BOOST_REQUIRE( d->FindRow( wxS( "F.Cu" ) ) );
    BOOST_CHECK( d->FindRow( wxS( "F.Cu" ) )->LastWidth == std::optional<int>( 160000 ) );
    BOOST_CHECK( !d->FindRow( wxS( "F.Cu" ) )->WidthLocked );

    const std::vector<IMPEDANCE_ROW_JOB> jobs = IMPEDANCE_RECOMPUTE( *m_board ).PlanJobs( false, wxS( "SE50" ) );
    BOOST_CHECK( !jobs.empty() );
    BOOST_CHECK( std::all_of( jobs.begin(), jobs.end(),
                              []( const IMPEDANCE_ROW_JOB& j ) { return j.Mode == IMPEDANCE_JOB_MODE::SOLVE; } ) );
    BOOST_CHECK( std::none_of( jobs.begin(), jobs.end(), []( const IMPEDANCE_ROW_JOB& j ) { return j.EditedOutside; } ) );

    BOOST_CHECK( !model.SetAuto( wxS( "SE50" ), false ) );
    BOOST_CHECK( !d->Auto );
}


BOOST_AUTO_TEST_CASE( WorstStatus )
{
    IMPEDANCE_PANEL_MODEL model( *m_board );
    model.AddRow( wxS( "SE50" ), B_Cu );

    const IMPEDANCE_PROFILE_VIEW view = model.View(
            wxS( "SE50" ), { solution( wxS( "SE50" ), F_Cu, IMPEDANCE_ROW_STATUS::OK ),
                             solution( wxS( "SE50" ), In2_Cu, IMPEDANCE_ROW_STATUS::AT_MINIMUM ),
                             solution( wxS( "SE50" ), B_Cu, IMPEDANCE_ROW_STATUS::OUT_OF_TOLERANCE ),
                             solution( wxS( "USB90" ), F_Cu, IMPEDANCE_ROW_STATUS::INVALID ) } );

    BOOST_CHECK( view.Worst == IMPEDANCE_ROW_STATUS::OUT_OF_TOLERANCE );
    BOOST_REQUIRE_EQUAL( view.Rows.size(), 3 );

    const IMPEDANCE_ROW_VIEW* f = findRow( view, F_Cu );
    const IMPEDANCE_ROW_VIEW* in2 = findRow( view, In2_Cu );
    const IMPEDANCE_ROW_VIEW* b = findRow( view, B_Cu );
    BOOST_REQUIRE( f && in2 && b );

    BOOST_CHECK_EQUAL( f->StatusText, wxString::FromUTF8( "\xE2\x9C\x93" ) );
    BOOST_CHECK( f->Tooltip.StartsWith( wxS( "Within tolerance" ) ) );
    BOOST_CHECK_EQUAL( in2->StatusText, wxString::FromUTF8( "\xE2\x9A\xA0 min" ) );
    BOOST_CHECK_EQUAL( b->StatusText, wxString::FromUTF8( "\xE2\x9C\x97 tol" ) );
    BOOST_CHECK( b->Tooltip.StartsWith( wxS( "Out of tolerance" ) ) );
    BOOST_CHECK( b->Tooltip.Contains( wxS( "detail" ) ) );
    BOOST_REQUIRE( f->Impedance.has_value() );
    BOOST_CHECK_CLOSE( *f->Impedance, 50.0, 1e-9 );
    BOOST_REQUIRE( f->DelayPsPerMm.has_value() );
    BOOST_CHECK_CLOSE( *f->DelayPsPerMm, 6.0, 1e-9 );

    // Rows follow the copper order; F.Cu is a coated microstrip on this board
    BOOST_CHECK( view.Rows[0].Layer == F_Cu );
    BOOST_CHECK( view.Rows[2].Layer == B_Cu );
    BOOST_CHECK_EQUAL( f->Model, wxString::FromUTF8( "coated \xC2\xB5s" ) );
    BOOST_CHECK_EQUAL( f->LayerName, wxString( wxS( "F.Cu" ) ) );
}


BOOST_AUTO_TEST_CASE( BannerFormatsChanges )
{
    IMPEDANCE_PANEL_MODEL model( *m_board );
    BOOST_CHECK( model.BannerText().IsEmpty() );

    model.SetPendingChanges( { { wxS( "SE50" ), F_Cu, 130000, 124000, 0, 0 },
                               { wxS( "SE50" ), B_Cu, 130000, 124000, 0, 0 } } );

    const wxString arrow = wxString::FromUTF8( " \xE2\x86\x92 " );
    BOOST_CHECK_EQUAL( model.BannerText(), wxS( "Stackup changed: F.Cu 0.130" ) + arrow + wxS( "0.124 mm, B.Cu 0.130" )
                                                   + arrow + wxS( "0.124 mm" ) );

    model.SetPendingChanges( { { wxS( "USB90" ), F_Cu, 130000, 124000, 127000, 140000 } } );
    BOOST_CHECK_EQUAL( model.BannerText(), wxS( "Stackup changed: F.Cu 0.130" ) + arrow + wxS( "0.124 mm (gap 0.127" )
                                                   + arrow + wxS( "0.140 mm)" ) );

    model.AcknowledgeChanges();
    BOOST_CHECK( model.BannerText().IsEmpty() );
}


BOOST_AUTO_TEST_CASE( FabChangeSolvesAutoProfiles )
{
    data().Ensure( wxS( "SE50" ), true );
    data().Ensure( wxS( "USB90" ), false );

    IMPEDANCE_PANEL_MODEL model( *m_board );

    IMPEDANCE_FAB_ALLOWANCES fab;
    fab.EtchReduction = 0;

    const std::vector<wxString> toSolve = model.SetFabAllowances( fab );
    BOOST_CHECK_EQUAL( toSolve.size(), 1 );
    BOOST_CHECK( toSolve == std::vector<wxString>{ wxS( "SE50" ) } );
    BOOST_CHECK_EQUAL( data().Fab.EtchReduction, 0 );

    // Back to the defaults with no managed profiles: nothing to write
    BOOST_CHECK( model.SetFabAllowances( IMPEDANCE_FAB_ALLOWANCES() ).size() == 1 );
    data().Profiles.clear();
    BOOST_CHECK( model.SetFabAllowances( IMPEDANCE_FAB_ALLOWANCES() ).empty() );
    BOOST_CHECK( data().IsEmpty() );
}


BOOST_AUTO_TEST_CASE( ViewListsNetclasses )
{
    IMPEDANCE_PANEL_MODEL model( *m_board );

    const IMPEDANCE_PROFILE_VIEW usb = model.View( wxS( "USB90" ), {} );
    BOOST_CHECK( usb.Netclasses == std::vector<wxString>{ wxS( "USB" ) } );
    BOOST_CHECK( !usb.CanDelete );
    BOOST_CHECK( usb.Differential );
    BOOST_CHECK_CLOSE( usb.Target, 90.0, 1e-9 );
    BOOST_CHECK( !usb.Managed );
    BOOST_CHECK( !usb.Auto );
    BOOST_CHECK_CLOSE( usb.TolerancePct, 10.0, 1e-9 );
}


BOOST_AUTO_TEST_CASE( EditsOnMissingProfileAreRefused )
{
    IMPEDANCE_PANEL_MODEL model( *m_board );

    BOOST_CHECK( !model.SetWidth( wxS( "Nope" ), F_Cu, 100000 ) );
    BOOST_CHECK( !model.SetTarget( wxS( "Nope" ), 50.0 ) );
    BOOST_CHECK( !model.AddRow( wxS( "Nope" ), F_Cu ) );
    BOOST_CHECK( !data().Find( wxS( "Nope" ) ) );
    BOOST_CHECK( model.View( wxS( "Nope" ), {} ).Rows.empty() );
}


// An edit whose own solve never lands (superseded in the panel) is still caught by the next recompute
BOOST_AUTO_TEST_CASE( EditForcesNextRecompute )
{
    data().Ensure( wxS( "SE50" ), true );
    RecomputeImpedanceProfiles( *m_board );

    BOOST_REQUIRE( entry( wxS( "SE50" ), F_Cu ) );
    const int before = entry( wxS( "SE50" ), F_Cu )->GetWidth();

    IMPEDANCE_PANEL_MODEL model( *m_board );
    BOOST_CHECK( model.SetTarget( wxS( "SE50" ), 60.0 ) );

    BOOST_CHECK( !RecomputeImpedanceProfiles( *m_board ).empty() );
    BOOST_CHECK( entry( wxS( "SE50" ), F_Cu )->GetWidth() < before );     // 60 ohm: narrower
}


// A copy of an auto profile keeps following the stackup, like its source
BOOST_AUTO_TEST_CASE( DuplicatedAutoProfileIsSolved )
{
    data().Ensure( wxS( "SE50" ), true );
    RecomputeImpedanceProfiles( *m_board );

    IMPEDANCE_PANEL_MODEL model( *m_board );
    BOOST_CHECK( model.DuplicateProfile( wxS( "SE50" ), wxS( "SE50 copy" ) ) );

    const std::vector<IMPEDANCE_ROW_JOB> jobs = IMPEDANCE_RECOMPUTE( *m_board ).PlanJobs( false, wxS( "SE50 copy" ) );
    BOOST_REQUIRE( !jobs.empty() );

    for( const IMPEDANCE_ROW_JOB& job : jobs )
        BOOST_CHECK( !job.EditedOutside );

    RecomputeImpedanceProfiles( *m_board );

    for( BOARD_STACKUP_ITEM* item : m_board->GetDesignSettings().GetStackupDescriptor().GetList() )
    {
        if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC && item->GetDielectricLayerId() == 1 )
            item->SetThickness( 120000 );
    }

    int changedProfiles = 0;

    for( const IMPEDANCE_CHANGE& change : RecomputeImpedanceProfiles( *m_board ) )
    {
        if( change.Layer == F_Cu && ( change.Profile == wxS( "SE50" ) || change.Profile == wxS( "SE50 copy" ) ) )
            changedProfiles++;
    }

    BOOST_CHECK_EQUAL( changedProfiles, 2 );
}


BOOST_AUTO_TEST_SUITE_END()
