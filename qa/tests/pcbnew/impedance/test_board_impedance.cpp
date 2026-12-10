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
 * BOARD_IMPEDANCE: the board adapter between BOARD_STACKUP / tuning profiles and the stackup
 * impedance calculator (kicad-custom impedance profiles).  Fixtures: JLCPCB's JLC06161H-3313 and
 * JLC04161H-7628 stackups, entered exactly as the calculator core's tests model them.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <pcbnew_utils/board_test_utils.h>

#include <regex>

#include <board.h>
#include <board_design_settings.h>
#include <board_stackup_manager/board_stackup.h>
#include <impedance/board_impedance.h>
#include <netclass.h>
#include <project.h>
#include <project/net_settings.h>
#include <project/project_file.h>
#include <project/tuning_profiles.h>
#include <settings/settings_manager.h>
#include <transline_calculations/units_scales.h>


using ITEM = STACKUP_IMPEDANCE::IMPEDANCE_STACKUP_ITEM;

namespace
{

constexpr double MIL = TRANSLINE_CALCULATIONS::UNIT_MIL;
constexpr double MM = 1e-3;


struct EXPECTED_ITEM
{
    ITEM::TYPE Type;
    double     Thickness; ///< metres
    double     EpsilonR;
    bool       IsCore;
};


/// The core test's jlc06161h3313(), item by item
const std::vector<EXPECTED_ITEM> JLC6 = {
    { ITEM::TYPE::SOLDERMASK, 1.0 * MIL, 3.8, false },
    { ITEM::TYPE::COPPER, 1.6 * MIL, 1.0, false },     // L1
    { ITEM::TYPE::DIELECTRIC, 0.0994 * MM, 4.3, false },
    { ITEM::TYPE::COPPER, 0.6 * MIL, 1.0, false },     // L2
    { ITEM::TYPE::DIELECTRIC, 0.55 * MM, 4.3, true },
    { ITEM::TYPE::COPPER, 0.6 * MIL, 1.0, false },     // L3
    { ITEM::TYPE::DIELECTRIC, 0.1088 * MM, 4.2, false },
    { ITEM::TYPE::COPPER, 0.6 * MIL, 1.0, false },     // L4
    { ITEM::TYPE::DIELECTRIC, 0.55 * MM, 4.3, true },
    { ITEM::TYPE::COPPER, 0.6 * MIL, 1.0, false },     // L5
    { ITEM::TYPE::DIELECTRIC, 0.0994 * MM, 4.3, false },
    { ITEM::TYPE::COPPER, 1.6 * MIL, 1.0, false },     // L6
    { ITEM::TYPE::SOLDERMASK, 1.0 * MIL, 3.8, false },
};


/// The core test's jlc04161h7628()
const std::vector<EXPECTED_ITEM> JLC4 = {
    { ITEM::TYPE::SOLDERMASK, 1.0 * MIL, 3.8, false },
    { ITEM::TYPE::COPPER, 1.6 * MIL, 1.0, false },     // L1
    { ITEM::TYPE::DIELECTRIC, 0.2104 * MM, 4.4, false },
    { ITEM::TYPE::COPPER, 0.6 * MIL, 1.0, false },     // L2
    { ITEM::TYPE::DIELECTRIC, 1.065 * MM, 4.6, true },
    { ITEM::TYPE::COPPER, 0.6 * MIL, 1.0, false },     // L3
    { ITEM::TYPE::DIELECTRIC, 0.2104 * MM, 4.4, false },
    { ITEM::TYPE::COPPER, 1.6 * MIL, 1.0, false },     // L4
    { ITEM::TYPE::SOLDERMASK, 1.0 * MIL, 3.8, false },
};


void checkItems( const STACKUP_IMPEDANCE::IMPEDANCE_STACKUP& aMapped, const std::vector<EXPECTED_ITEM>& aExpected )
{
    BOOST_REQUIRE_EQUAL( aMapped.Items.size(), aExpected.size() );

    for( size_t i = 0; i < aExpected.size(); ++i )
    {
        BOOST_TEST_CONTEXT( "item " << i )
        {
            BOOST_CHECK( aMapped.Items[i].Type == aExpected[i].Type );
            BOOST_CHECK_SMALL( aMapped.Items[i].Thickness - aExpected[i].Thickness, 1e-12 );
            BOOST_CHECK_EQUAL( aMapped.Items[i].EpsilonR, aExpected[i].EpsilonR );
            BOOST_CHECK_EQUAL( aMapped.Items[i].IsCore, aExpected[i].IsCore );
        }
    }
}


BOARD_STACKUP_ITEM* findItem( BOARD_STACKUP& aStackup, BOARD_STACKUP_ITEM_TYPE aType, PCB_LAYER_ID aLayer,
                              int aDielectricId = 0 )
{
    for( BOARD_STACKUP_ITEM* item : aStackup.GetList() )
    {
        if( item->GetType() != aType )
            continue;

        if( aType == BS_ITEM_TYPE_DIELECTRIC ? item->GetDielectricLayerId() == aDielectricId
                                             : item->GetBrdLayerId() == aLayer )
        {
            return item;
        }
    }

    return nullptr;
}

} // namespace


struct BOARD_IMPEDANCE_FIXTURE
{
    void load( const wxString& aName ) { KI_TEST::LoadBoard( m_settingsManager, wxS( "impedance/" ) + aName, m_board ); }

    NETCLASS* netclass( const wxString& aName )
    {
        return m_board->GetDesignSettings().m_NetSettings->GetNetClassByName( aName ).get();
    }

    TUNING_PROFILE& profile( const wxString& aName )
    {
        return m_board->GetProject()->GetProjectFile().TuningProfileParameters()->GetTuningProfile( aName );
    }

    BOARD_STACKUP stackup() const { return m_board->GetStackupOrDefault(); }

    SETTINGS_MANAGER       m_settingsManager;
    std::unique_ptr<BOARD> m_board;
};


BOOST_FIXTURE_TEST_SUITE( BoardImpedance, BOARD_IMPEDANCE_FIXTURE )


BOOST_AUTO_TEST_CASE( MapsJlc6LayerStackup )
{
    load( wxS( "jlc06161h_3313" ) );

    STACKUP_IMPEDANCE::IMPEDANCE_STACKUP mapped = BOARD_IMPEDANCE::MapStackup( stackup(), {} );
    checkItems( mapped, JLC6 );
    BOOST_CHECK_SMALL( mapped.EtchReduction - 0.5 * MIL, 1e-12 );
    BOOST_CHECK_SMALL( mapped.SolderMaskOverTrace - 0.6 * MIL, 1e-12 );
    BOOST_CHECK_SMALL( mapped.SolderMaskBetweenTraces - 1.0 * MIL, 1e-12 );

    load( wxS( "jlc04161h_7628" ) );
    checkItems( BOARD_IMPEDANCE::MapStackup( stackup(), {} ), JLC4 );
}


BOOST_AUTO_TEST_CASE( DielectricHeights )
{
    load( wxS( "jlc06161h_3313" ) );

    const BOARD_STACKUP   s = stackup();
    const BOARD_IMPEDANCE imp( *m_board );

    BOOST_CHECK_EQUAL( BOARD_IMPEDANCE::DielectricHeight( s, F_Cu, In1_Cu ), 99400 );
    BOOST_CHECK_EQUAL( BOARD_IMPEDANCE::DielectricHeight( s, In2_Cu, In1_Cu ), 550000 );
    BOOST_CHECK_EQUAL( BOARD_IMPEDANCE::DielectricHeight( s, F_Cu, In2_Cu ), 99400 + 15240 + 550000 );
    BOOST_CHECK_EQUAL( BOARD_IMPEDANCE::DielectricHeight( s, In1_Cu, F_Cu ),
                       BOARD_IMPEDANCE::DielectricHeight( s, F_Cu, In1_Cu ) );
    BOOST_CHECK_EQUAL( BOARD_IMPEDANCE::DielectricHeight( s, F_Cu, F_Cu ), 0 );

    for( auto [a, b] : { std::pair{ F_Cu, In1_Cu }, std::pair{ In2_Cu, In1_Cu }, std::pair{ F_Cu, In2_Cu },
                         std::pair{ In1_Cu, F_Cu }, std::pair{ F_Cu, F_Cu }, std::pair{ In4_Cu, B_Cu } } )
    {
        BOOST_CHECK_EQUAL( imp.GetDielectricHeight( a, b ), BOARD_IMPEDANCE::DielectricHeight( s, a, b ) );
    }
}


BOOST_AUTO_TEST_CASE( DefaultReferences )
{
    load( wxS( "jlc06161h_3313" ) );

    const BOARD_IMPEDANCE imp( *m_board );
    bool                  fromProfile = true;

    BOOST_CHECK( imp.GetReferenceLayers( F_Cu, nullptr, &fromProfile ) == REFERENCE_LAYERS( UNDEFINED_LAYER, In1_Cu ) );
    BOOST_CHECK( !fromProfile );
    BOOST_CHECK( imp.GetReferenceLayers( In2_Cu ) == REFERENCE_LAYERS( In1_Cu, In3_Cu ) );
    BOOST_CHECK( imp.GetReferenceLayers( B_Cu ) == REFERENCE_LAYERS( In4_Cu, UNDEFINED_LAYER ) );

    // A netclass without a profile, or a profile without a row for the layer: adjacent copper
    fromProfile = true;
    BOOST_CHECK( imp.GetReferenceLayers( B_Cu, netclass( wxS( "SE50" ) ), &fromProfile )
                 == REFERENCE_LAYERS( In4_Cu, UNDEFINED_LAYER ) );
    BOOST_CHECK( !fromProfile );
}


BOOST_AUTO_TEST_CASE( ProfileReferences )
{
    load( wxS( "jlc06161h_3313" ) );

    TUNING_PROFILE& se50 = profile( wxS( "SE50" ) );

    auto setRefs = [&]( PCB_LAYER_ID aTop, PCB_LAYER_ID aBottom )
    {
        for( DELAY_PROFILE_TRACK_PROPAGATION_ENTRY& entry : se50.m_TrackPropagationEntries )
        {
            if( entry.GetSignalLayer() == In2_Cu )
            {
                entry.SetTopReferenceLayer( aTop );
                entry.SetBottomReferenceLayer( aBottom );
                se50.m_TrackPropagationEntriesMap[In2_Cu] = entry;
            }
        }
    };

    setRefs( In1_Cu, In4_Cu );

    {
        const BOARD_IMPEDANCE imp( *m_board );
        bool                  fromProfile = false;

        BOOST_CHECK( imp.GetReferenceLayers( In2_Cu, netclass( wxS( "SE50" ) ), &fromProfile )
                     == REFERENCE_LAYERS( In1_Cu, In4_Cu ) );
        BOOST_CHECK( fromProfile );
        BOOST_CHECK( imp.FindProfile( netclass( wxS( "SE50" ) ) ) != nullptr );
        BOOST_CHECK( imp.FindProfile( netclass( wxS( "Default" ) ) ) == nullptr );
    }

    setRefs( UNDEFINED_LAYER, UNDEFINED_LAYER );

    {
        const BOARD_IMPEDANCE imp( *m_board );
        bool                  fromProfile = true;

        BOOST_CHECK( imp.GetReferenceLayers( In2_Cu, netclass( wxS( "SE50" ) ), &fromProfile )
                     == REFERENCE_LAYERS( In1_Cu, In3_Cu ) );
        BOOST_CHECK( !fromProfile );
    }
}


BOOST_AUTO_TEST_CASE( Models )
{
    load( wxS( "jlc06161h_3313" ) );

    const BOARD_IMPEDANCE imp( *m_board );

    BOOST_CHECK( imp.GetModel( F_Cu, imp.GetReferenceLayers( F_Cu ) ) == IMPEDANCE_MODEL::COATED_MICROSTRIP );
    BOOST_CHECK( imp.GetModel( B_Cu, imp.GetReferenceLayers( B_Cu ) ) == IMPEDANCE_MODEL::COATED_MICROSTRIP );
    BOOST_CHECK( imp.GetModel( In2_Cu, { In1_Cu, In3_Cu } ) == IMPEDANCE_MODEL::OFFSET_STRIPLINE );
    BOOST_CHECK( imp.GetModel( In2_Cu, { In1_Cu, UNDEFINED_LAYER } ) == IMPEDANCE_MODEL::EMBEDDED_MICROSTRIP );
    BOOST_CHECK( imp.GetModel( In2_Cu, { UNDEFINED_LAYER, UNDEFINED_LAYER } ) == IMPEDANCE_MODEL::NONE );
    BOOST_CHECK( imp.GetModel( In2_Cu, { In3_Cu, In1_Cu } ) == IMPEDANCE_MODEL::NONE );

    // The same dielectric on both sides of In2
    BOARD_STACKUP       symmetric = stackup();
    BOARD_STACKUP_ITEM* below = findItem( symmetric, BS_ITEM_TYPE_DIELECTRIC, UNDEFINED_LAYER, 3 );
    BOOST_REQUIRE( below );
    below->SetThickness( 550000 );
    below->SetEpsilonR( 4.3 );

    const BOARD_IMPEDANCE sym( *m_board, symmetric, IMPEDANCE_FAB_ALLOWANCES() );
    BOOST_CHECK( sym.GetModel( In2_Cu, { In1_Cu, In3_Cu } ) == IMPEDANCE_MODEL::STRIPLINE );
}


BOOST_AUTO_TEST_CASE( BareOuterLayerWithoutMask )
{
    load( wxS( "jlc06161h_3313" ) );

    BOARD_STACKUP       bare = stackup();
    BOARD_STACKUP_ITEM* mask = findItem( bare, BS_ITEM_TYPE_SOLDERMASK, F_Mask );
    BOOST_REQUIRE( mask );
    mask->SetEnabled( false );

    const STACKUP_IMPEDANCE::IMPEDANCE_STACKUP mapped = BOARD_IMPEDANCE::MapStackup( bare, {} );
    BOOST_REQUIRE( !mapped.Items.empty() );
    BOOST_CHECK( mapped.Items.front().Type == ITEM::TYPE::COPPER );

    const BOARD_IMPEDANCE imp( *m_board, bare, IMPEDANCE_FAB_ALLOWANCES() );
    BOOST_CHECK( imp.GetModel( F_Cu, { UNDEFINED_LAYER, In1_Cu } ) == IMPEDANCE_MODEL::MICROSTRIP );
    BOOST_CHECK( imp.GetModel( B_Cu, { In4_Cu, UNDEFINED_LAYER } ) == IMPEDANCE_MODEL::COATED_MICROSTRIP );
}


BOOST_AUTO_TEST_CASE( FingerprintIgnoresIrrelevantEdits )
{
    load( wxS( "jlc06161h_3313" ) );

    const IMPEDANCE_FAB_ALLOWANCES fab;
    const wxString                 base = BOARD_IMPEDANCE::Fingerprint( stackup(), fab );

    BOOST_CHECK( std::regex_match( base.ToStdString(), std::regex( "^fnv1a64:[0-9a-f]{16}$" ) ) );
    BOOST_CHECK_EQUAL( BOARD_IMPEDANCE( *m_board ).GetFingerprint(), base );

    auto fingerprintAfter = [&]( const std::function<void( BOARD_STACKUP& )>& aEdit )
    {
        BOARD_STACKUP s = stackup();
        aEdit( s );
        return BOARD_IMPEDANCE::Fingerprint( s, fab );
    };

    auto prepreg1 = []( BOARD_STACKUP& s ) { return findItem( s, BS_ITEM_TYPE_DIELECTRIC, UNDEFINED_LAYER, 1 ); };

    BOOST_CHECK_EQUAL( fingerprintAfter( [&]( BOARD_STACKUP& s ) { prepreg1( s )->SetColor( wxS( "Blue" ) ); } ), base );
    BOOST_CHECK_EQUAL( fingerprintAfter( [&]( BOARD_STACKUP& s ) { prepreg1( s )->SetMaterial( wxS( "Foo" ) ); } ), base );
    BOOST_CHECK_EQUAL( fingerprintAfter( [&]( BOARD_STACKUP& s ) { prepreg1( s )->SetLossTangent( 0.5 ); } ), base );
    BOOST_CHECK_EQUAL( fingerprintAfter( [&]( BOARD_STACKUP& s )
                                         { findItem( s, BS_ITEM_TYPE_SILKSCREEN, F_SilkS )->SetColor( wxS( "Red" ) ); } ),
                       base );

    BOOST_CHECK_NE( fingerprintAfter( [&]( BOARD_STACKUP& s ) { prepreg1( s )->SetEpsilonR( 4.31 ); } ), base );
    BOOST_CHECK_NE( fingerprintAfter( [&]( BOARD_STACKUP& s )
                                      { prepreg1( s )->SetThickness( prepreg1( s )->GetThickness() + 1000 ); } ),
                    base );
    BOOST_CHECK_NE( fingerprintAfter( [&]( BOARD_STACKUP& s )
                                      { findItem( s, BS_ITEM_TYPE_SOLDERMASK, F_Mask )->SetThickness( 30000 ); } ),
                    base );

    IMPEDANCE_FAB_ALLOWANCES noEtch;
    noEtch.EtchReduction = 0;
    BOOST_CHECK_NE( BOARD_IMPEDANCE::Fingerprint( stackup(), noEtch ), base );
}


BOOST_AUTO_TEST_CASE( DefaultStackupAnalyses )
{
    BOARD board;
    board.SetCopperLayerCount( 2 );

    const BOARD_IMPEDANCE imp( board );
    BOOST_CHECK_EQUAL( imp.CopperIndex( F_Cu ), 0 );
    BOOST_CHECK_EQUAL( imp.CopperIndex( B_Cu ), 1 );
    BOOST_CHECK_EQUAL( imp.CopperIndex( In1_Cu ), -1 );

    int copper = 0;

    for( const ITEM& item : imp.GetStackup().Items )
        copper += item.Type == ITEM::TYPE::COPPER ? 1 : 0;

    BOOST_CHECK_EQUAL( copper, 2 );
    BOOST_CHECK( imp.GetReferenceLayers( F_Cu ) == REFERENCE_LAYERS( UNDEFINED_LAYER, B_Cu ) );
}


BOOST_AUTO_TEST_SUITE_END()
