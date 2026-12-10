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
 * @file test_impedance_routing_meter.cpp
 * kicad-custom impedance profiles: what the live meter shows while routing.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <pcbnew_utils/board_test_utils.h>

#include <cmath>

#include <board.h>
#include <impedance/board_impedance.h>
#include <impedance/impedance_cache.h>
#include <impedance/impedance_recompute.h>
#include <impedance/impedance_routing_meter.h>
#include <netinfo.h>
#include <project.h>
#include <project/project_file.h>
#include <settings/settings_manager.h>


struct IMPEDANCE_ROUTING_METER_FIXTURE
{
    IMPEDANCE_ROUTING_METER_FIXTURE()
    {
        KI_TEST::LoadBoard( m_settingsManager, wxS( "impedance/jlc06161h_3313" ), m_board );
    }

    ~IMPEDANCE_ROUTING_METER_FIXTURE() { m_cache.WaitIdle(); }

    IMPEDANCE_PROJECT_DATA& data() { return m_board->GetProject()->GetProjectFile().m_ImpedanceData; }

    /// SE50 and USB90 managed (Auto on), then a fresh snapshot and cache
    void manage()
    {
        data().Ensure( wxS( "SE50" ), true );
        data().Ensure( wxS( "USB90" ), true );
        refresh();
    }

    void refresh()
    {
        m_cache.WaitIdle();
        m_impedance = std::make_shared<BOARD_IMPEDANCE>( *m_board );

        std::shared_ptr<const BOARD_IMPEDANCE> imp = m_impedance;
        m_cache.Reset( [imp]( const IMPEDANCE_KEY& aKey ) { return imp->Analyse( aKey ); },
                       imp->GetFingerprint() );
    }

    IMPEDANCE_ROUTING_STATE single( const wxString& aNet, PCB_LAYER_ID aLayer, int aWidth )
    {
        IMPEDANCE_ROUTING_STATE state;
        state.Nets = { m_board->FindNet( aNet ) };
        state.Layer = aLayer;
        state.Width = aWidth;
        return state;
    }

    IMPEDANCE_ROUTING_STATE pair( PCB_LAYER_ID aLayer, int aWidth, int aGap )
    {
        IMPEDANCE_ROUTING_STATE state;
        state.Nets = { m_board->FindNet( wxS( "USB_D+" ) ), m_board->FindNet( wxS( "USB_D-" ) ) };
        state.Layer = aLayer;
        state.Width = aWidth;
        state.Gap = aGap;
        state.DiffPair = true;
        return state;
    }

    /// The display once the cache has the value
    IMPEDANCE_ROUTING_DISPLAY settled( IMPEDANCE_ROUTING_METER& aMeter, const IMPEDANCE_ROUTING_STATE& aState )
    {
        aMeter.Update( *m_impedance, aState, true );
        m_cache.WaitIdle();
        return aMeter.Update( *m_impedance, aState, true );
    }

    SETTINGS_MANAGER                 m_settingsManager;
    std::unique_ptr<BOARD>           m_board;
    std::shared_ptr<BOARD_IMPEDANCE> m_impedance;
    IMPEDANCE_CACHE                  m_cache;
};


BOOST_FIXTURE_TEST_SUITE( ImpedanceRoutingMeter, IMPEDANCE_ROUTING_METER_FIXTURE )


BOOST_AUTO_TEST_CASE( HiddenWhenDisabled )
{
    manage();
    IMPEDANCE_ROUTING_METER meter( m_cache );

    BOOST_CHECK( !meter.Update( *m_impedance, single( wxS( "SIG50" ), F_Cu, 150876 ), false ).Visible );
}


BOOST_AUTO_TEST_CASE( HiddenWithoutProfile )
{
    manage();
    IMPEDANCE_ROUTING_METER meter( m_cache );

    BOOST_CHECK( !meter.Update( *m_impedance, single( wxS( "N1" ), B_Cu, 200000 ), true ).Visible );

    IMPEDANCE_ROUTING_STATE none;
    none.Layer = F_Cu;
    none.Width = 150000;
    BOOST_CHECK( !meter.Update( *m_impedance, none, true ).Visible );
}


BOOST_AUTO_TEST_CASE( HiddenForUnmanagedProfile )
{
    refresh();     // no data entries
    IMPEDANCE_ROUTING_METER meter( m_cache );

    BOOST_CHECK( !meter.Update( *m_impedance, single( wxS( "SIG50" ), F_Cu, 150876 ), true ).Visible );
}


BOOST_AUTO_TEST_CASE( ComputingThenValue )
{
    manage();
    IMPEDANCE_ROUTING_METER       meter( m_cache );
    const IMPEDANCE_ROUTING_STATE state = single( wxS( "SIG50" ), F_Cu, 150876 );

    const IMPEDANCE_ROUTING_DISPLAY first = meter.Update( *m_impedance, state, true );
    BOOST_CHECK( first.Visible );
    BOOST_CHECK_EQUAL( first.ValueText, wxString::FromUTF8( "\xE2\x80\xA6" ) );
    BOOST_CHECK( !first.Meter.has_value() );

    m_cache.WaitIdle();
    const IMPEDANCE_ROUTING_DISPLAY shown = meter.Update( *m_impedance, state, true );

    BOOST_CHECK( shown.Visible );
    BOOST_REQUIRE( shown.Meter.has_value() );
    BOOST_CHECK( shown.Meter->Zone == IMPEDANCE_ZONE::GREEN );
    BOOST_CHECK_LE( std::abs( shown.Meter->PercentOff ), 2.0 );
    BOOST_CHECK_EQUAL( shown.Title, wxString::FromUTF8( "SE50 \xC2\xB7 F.Cu" ) );
    BOOST_CHECK_EQUAL( shown.TargetText, wxString::FromUTF8( "50 \xCE\xA9 \xC2\xB1 10%" ) );
    BOOST_CHECK( shown.ValueText.EndsWith( wxString::FromUTF8( " \xCE\xA9" ) ) );
}


BOOST_AUTO_TEST_CASE( DiffPairUsesGap )
{
    manage();
    IMPEDANCE_ROUTING_METER meter( m_cache );

    const IMPEDANCE_ROUTING_DISPLAY shown = settled( meter, pair( F_Cu, 135636, 152400 ) );

    BOOST_CHECK( shown.Visible );
    BOOST_REQUIRE( shown.Meter.has_value() );
    BOOST_CHECK_LE( std::abs( shown.Meter->PercentOff ), 2.0 );
    BOOST_CHECK_EQUAL( shown.Title, wxString::FromUTF8( "USB90 \xC2\xB7 F.Cu" ) );
}


BOOST_AUTO_TEST_CASE( ModeMustMatchProfile )
{
    manage();
    IMPEDANCE_ROUTING_METER meter( m_cache );

    // A pair net routed as a single track, and a single-ended net in diff-pair mode
    BOOST_CHECK( !meter.Update( *m_impedance, single( wxS( "USB_D+" ), F_Cu, 135636 ), true ).Visible );

    IMPEDANCE_ROUTING_STATE state = single( wxS( "SIG50" ), F_Cu, 150876 );
    state.DiffPair = true;
    state.Gap = 152400;
    BOOST_CHECK( !meter.Update( *m_impedance, state, true ).Visible );
}


BOOST_AUTO_TEST_CASE( LayerSwitchChangesValue )
{
    manage();
    IMPEDANCE_ROUTING_METER meter( m_cache );

    const IMPEDANCE_ROUTING_DISPLAY top = settled( meter, single( wxS( "SIG50" ), F_Cu, 150876 ) );
    const IMPEDANCE_ROUTING_DISPLAY inner = settled( meter, single( wxS( "SIG50" ), In2_Cu, 150876 ) );

    BOOST_REQUIRE( top.Meter.has_value() && inner.Meter.has_value() );
    BOOST_CHECK_GT( std::abs( top.Meter->PercentOff - inner.Meter->PercentOff ), 1.0 );
    BOOST_CHECK_EQUAL( inner.Title, wxString::FromUTF8( "SE50 \xC2\xB7 In2.Cu" ) );
}


BOOST_AUTO_TEST_CASE( PrewarmFillsCache )
{
    data().Ensure( wxS( "SE50" ), true );
    data().Ensure( wxS( "USB90" ), true );
    BOOST_REQUIRE( !RecomputeImpedanceProfiles( *m_board, true ).empty() );
    refresh();

    IMPEDANCE_ROUTING_METER meter( m_cache );
    meter.Prewarm( *m_impedance, single( wxS( "SIG50" ), F_Cu, 150000 ) );
    m_cache.WaitIdle();

    const TUNING_PROFILE* se50 = m_impedance->FindProfile( wxS( "SE50" ) );
    BOOST_REQUIRE( se50 );

    for( const DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& entry : se50->m_TrackPropagationEntries )
    {
        BOOST_REQUIRE_GT( entry.GetWidth(), 0 );

        IMPEDANCE_KEY key;
        key.Layer = entry.GetSignalLayer();
        key.Width = entry.GetWidth();
        key.TopRef = entry.GetTopReferenceLayer();
        key.BottomRef = entry.GetBottomReferenceLayer();

        BOOST_CHECK_MESSAGE( m_cache.Get( key ).has_value(), "row " << entry.GetSignalLayer() );
    }
}


BOOST_AUTO_TEST_SUITE_END()
