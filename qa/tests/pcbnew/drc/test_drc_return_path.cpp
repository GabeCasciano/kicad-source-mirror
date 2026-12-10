/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 3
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
 * kicad-custom: return-path (reference-plane) DRC — geometry helpers, reference-layer
 * resolution, the gap check and the stitching check, on boards built in code.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <qa_utils/file_utils.h>
#include <pcbnew_utils/board_test_utils.h>

#include <algorithm>

#include <wx/ffile.h>
#include <wx/filename.h>

#include <base_units.h>
#include <board.h>
#include <board_design_settings.h>
#include <board_stackup_manager/board_stackup.h>
#include <drc/drc_engine.h>
#include <drc/drc_item.h>
#include <drc/drc_return_path.h>
#include <footprint.h>
#include <impedance/board_impedance.h>
#include <impedance/impedance_recompute.h>
#include <netclass.h>
#include <netinfo.h>
#include <pad.h>
#include <pcb_marker.h>
#include <pcb_shape.h>
#include <pcb_track.h>
#include <project.h>
#include <project/net_settings.h>
#include <project/project_file.h>
#include <project/tuning_profiles.h>
#include <settings/settings_manager.h>
#include <zone.h>


namespace
{

int mm( double aMm )
{
    return pcbIUScale.mmToIU( aMm );
}


VECTOR2I pt( double aX, double aY )
{
    return VECTOR2I( mm( aX ), mm( aY ) );
}


double toMm( int aIU )
{
    return pcbIUScale.IUTomm( aIU );
}


SHAPE_POLY_SET rect( double x0, double y0, double x1, double y1 )
{
    SHAPE_POLY_SET poly;
    poly.NewOutline();
    poly.Append( mm( x0 ), mm( y0 ) );
    poly.Append( mm( x1 ), mm( y0 ) );
    poly.Append( mm( x1 ), mm( y1 ) );
    poly.Append( mm( x0 ), mm( y1 ) );
    return poly;
}


double areaMm2( SHAPE_POLY_SET aPoly )
{
    return aPoly.Area() / ( (double) mm( 1 ) * mm( 1 ) );
}

} // namespace


struct RETURN_PATH_FIXTURE
{
    RETURN_PATH_FIXTURE()
    {
        m_settingsManager.LoadProject( "" );
        m_board = std::make_unique<BOARD>();
        m_board->SetProject( &m_settingsManager.Prj() );

        PCB_SHAPE* edge = new PCB_SHAPE( m_board.get(), SHAPE_T::RECTANGLE );
        edge->SetLayer( Edge_Cuts );
        edge->SetStart( pt( 0, 0 ) );
        edge->SetEnd( pt( 60, 40 ) );
        edge->SetStroke( STROKE_PARAMS( mm( 0.05 ), LINE_STYLE::SOLID ) );
        m_board->Add( edge );

        Stackup( { 0.2, 1.0, 0.2 } );
    }

    ~RETURN_PATH_FIXTURE()
    {
        if( m_board )
        {
            m_board->GetDesignSettings().m_DRCEngine.reset();
            m_board->SetProject( nullptr );
        }
    }

    /// Copper layers = size() + 1, dielectric thicknesses top to bottom, in mm.
    void Stackup( const std::vector<double>& aDielectricsMm )
    {
        BOARD_DESIGN_SETTINGS& bds = m_board->GetDesignSettings();
        int                    copperCount = (int) aDielectricsMm.size() + 1;

        m_board->SetCopperLayerCount( copperCount );

        BOARD_STACKUP& stackup = bds.GetStackupDescriptor();
        stackup.RemoveAll();
        stackup.BuildDefaultStackupList( &bds, copperCount );

        size_t ii = 0;

        for( BOARD_STACKUP_ITEM* item : stackup.GetList() )
        {
            if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC && ii < aDielectricsMm.size() )
                item->SetThickness( mm( aDielectricsMm[ii++] ) );
        }

        BOOST_REQUIRE_EQUAL( ii, aDielectricsMm.size() );
        bds.m_HasStackup = true;
    }

    NETINFO_ITEM* Net( const wxString& aName )
    {
        if( NETINFO_ITEM* net = m_board->FindNet( aName ) )
            return net;

        NETINFO_ITEM* net = new NETINFO_ITEM( m_board.get(), aName );
        m_board->Add( net );
        return net;
    }

    PCB_TRACK* Track( PCB_LAYER_ID aLayer, double x0, double y0, double x1, double y1,
                      const wxString& aNet = wxS( "SIG" ), double aW = 0.2 )
    {
        PCB_TRACK* track = new PCB_TRACK( m_board.get() );
        track->SetLayer( aLayer );
        track->SetStart( pt( x0, y0 ) );
        track->SetEnd( pt( x1, y1 ) );
        track->SetWidth( mm( aW ) );
        track->SetNetCode( Net( aNet )->GetNetCode() );
        m_board->Add( track );
        return track;
    }

    PCB_ARC* Arc( PCB_LAYER_ID aLayer, VECTOR2D aStart, VECTOR2D aMid, VECTOR2D aEnd,
                  const wxString& aNet = wxS( "SIG" ), double aW = 0.2 )
    {
        PCB_ARC* arc = new PCB_ARC( m_board.get() );
        arc->SetLayer( aLayer );
        arc->SetStart( pt( aStart.x, aStart.y ) );
        arc->SetMid( pt( aMid.x, aMid.y ) );
        arc->SetEnd( pt( aEnd.x, aEnd.y ) );
        arc->SetWidth( mm( aW ) );
        arc->SetNetCode( Net( aNet )->GetNetCode() );
        m_board->Add( arc );
        return arc;
    }

    PCB_VIA* Via( double x, double y, const wxString& aNet, PCB_LAYER_ID aTop = F_Cu,
                  PCB_LAYER_ID aBot = B_Cu )
    {
        PCB_VIA* via = new PCB_VIA( m_board.get() );
        via->SetPosition( pt( x, y ) );
        via->SetViaType( ( aTop == F_Cu && aBot == B_Cu ) ? VIATYPE::THROUGH : VIATYPE::BLIND );
        via->SetLayerPair( aTop, aBot );
        via->SetWidth( mm( 0.6 ) );
        via->SetDrill( mm( 0.3 ) );
        via->SetNetCode( Net( aNet )->GetNetCode() );
        m_board->Add( via );
        return via;
    }

    ZONE* Zone( PCB_LAYER_ID aLayer, double x0, double y0, double x1, double y1, const wxString& aNet,
                std::vector<BOX2D> aHolesMm = {} )
    {
        ZONE* zone = new ZONE( m_board.get() );
        zone->SetLayer( aLayer );
        zone->SetNetCode( Net( aNet )->GetNetCode() );
        zone->SetIslandRemovalMode( ISLAND_REMOVAL_MODE::NEVER );
        zone->AppendCorner( pt( x0, y0 ), -1 );
        zone->AppendCorner( pt( x1, y0 ), -1 );
        zone->AppendCorner( pt( x1, y1 ), -1 );
        zone->AppendCorner( pt( x0, y1 ), -1 );

        int holeIdx = 0;

        for( const BOX2D& hole : aHolesMm )
        {
            zone->Outline()->NewHole();
            VECTOR2D a = hole.GetOrigin();
            VECTOR2D b = hole.GetEnd();
            zone->AppendCorner( pt( a.x, a.y ), holeIdx );
            zone->AppendCorner( pt( b.x, a.y ), holeIdx );
            zone->AppendCorner( pt( b.x, b.y ), holeIdx );
            zone->AppendCorner( pt( a.x, b.y ), holeIdx );
            holeIdx++;
        }

        m_board->Add( zone );
        return zone;
    }

    /// Two SMD pads 0.6 x 0.6 mm on F.Cu, one per net.
    FOOTPRINT* TwoPadPart( VECTOR2D aPad1, const wxString& aNet1, VECTOR2D aPad2, const wxString& aNet2 )
    {
        FOOTPRINT* fp = new FOOTPRINT( m_board.get() );
        fp->SetReference( wxString::Format( wxS( "C%d" ), (int) m_board->Footprints().size() + 1 ) );
        fp->SetLayer( F_Cu );
        fp->SetAttributes( FP_SMD );

        auto addPad =
                [&]( const wxString& aNumber, VECTOR2D aPos, const wxString& aNet )
                {
                    PAD* pad = new PAD( fp );
                    pad->SetNumber( aNumber );
                    pad->SetAttribute( PAD_ATTRIB::SMD );
                    pad->SetShape( PADSTACK::ALL_LAYERS, PAD_SHAPE::RECTANGLE );
                    pad->SetSize( PADSTACK::ALL_LAYERS, VECTOR2I( mm( 0.6 ), mm( 0.6 ) ) );
                    pad->SetLayerSet( LSET( { F_Cu, F_Mask, F_Paste } ) );
                    pad->SetPosition( pt( aPos.x, aPos.y ) );
                    pad->SetNetCode( Net( aNet )->GetNetCode() );
                    fp->Add( pad );
                };

        addPad( wxS( "1" ), aPad1, aNet1 );
        addPad( wxS( "2" ), aPad2, aNet2 );
        m_board->Add( fp, ADD_MODE::APPEND );
        return fp;
    }

    /// A one-pad footprint with a plated through hole: pad 1.0 mm, drill 0.6 mm.
    FOOTPRINT* ThPad( double x, double y, const wxString& aNet )
    {
        FOOTPRINT* fp = new FOOTPRINT( m_board.get() );
        fp->SetReference( wxString::Format( wxS( "J%d" ), (int) m_board->Footprints().size() + 1 ) );
        fp->SetLayer( F_Cu );
        fp->SetAttributes( FP_THROUGH_HOLE );

        PAD* pad = new PAD( fp );
        pad->SetNumber( wxS( "1" ) );
        pad->SetAttribute( PAD_ATTRIB::PTH );
        pad->SetShape( PADSTACK::ALL_LAYERS, PAD_SHAPE::CIRCLE );
        pad->SetSize( PADSTACK::ALL_LAYERS, VECTOR2I( mm( 1.0 ), mm( 1.0 ) ) );
        pad->SetDrillSize( VECTOR2I( mm( 0.6 ), mm( 0.6 ) ) );
        pad->SetLayerSet( PAD::PTHMask() );
        pad->SetPosition( pt( x, y ) );
        pad->SetNetCode( Net( aNet )->GetNetCode() );
        fp->Add( pad );

        m_board->Add( fp, ADD_MODE::APPEND );
        return fp;
    }

    /// (version 1)(rule rp (condition "A.NetName == 'SIG'") (constraint return_path <aOptions>) <aExtra>)
    wxString Rule( const wxString& aOptions, const wxString& aExtra = wxEmptyString )
    {
        return wxString::Format( wxS( "(version 1)\n(rule rp (condition \"A.NetName == 'SIG'\")\n"
                                      "  (constraint return_path %s) %s)\n" ),
                                 aOptions, aExtra );
    }

    struct HIT
    {
        int                       code;
        VECTOR2I                  pos;
        int                       layer;
        std::shared_ptr<DRC_ITEM> item;
        size_t                    pathShapes;
    };

    std::vector<HIT> Run( const wxString& aRules, bool aFill = true )
    {
        BOARD_DESIGN_SETTINGS& bds = m_board->GetDesignSettings();

        std::unique_ptr<KI_TEST::SCOPED_TEMP_DIR> dir;
        wxFileName                                ruleFile;

        if( !aRules.IsEmpty() )
        {
            dir = std::make_unique<KI_TEST::SCOPED_TEMP_DIR>( wxS( "return_path" ) );
            ruleFile = wxFileName( dir->PathStr(), wxS( "return_path.kicad_dru" ) );

            wxFFile file( ruleFile.GetFullPath(), wxS( "w" ) );
            BOOST_REQUIRE( file.IsOpened() );
            file.Write( aRules );
            file.Close();
        }

        auto engine = std::make_shared<DRC_ENGINE>( m_board.get(), &bds );
        bds.m_DRCEngine = engine;
        engine->InitEngine( ruleFile );

        m_board->BuildConnectivity();

        if( aFill )
            KI_TEST::FillZones( m_board.get() );

        std::vector<HIT> hits;

        engine->SetViolationHandler(
                [&]( const std::shared_ptr<DRC_ITEM>& aItem, const VECTOR2I& aPos, int aLayer,
                     const std::function<void( PCB_MARKER* )>& aPathGenerator )
                {
                    int code = aItem->GetErrorCode();

                    if( code != DRCE_RETURN_PATH_GAP && code != DRCE_RETURN_PATH_STITCHING )
                        return;

                    PCB_MARKER marker( aItem, aPos, aLayer );

                    if( aPathGenerator )
                        aPathGenerator( &marker );

                    hits.push_back( { code, aPos, aLayer, aItem, marker.GetPath().size() } );
                } );

        engine->RunTests( EDA_UNITS::MM, true, false );
        engine->ClearViolationHandler();

        std::sort( hits.begin(), hits.end(),
                   []( const HIT& a, const HIT& b )
                   {
                       if( a.code != b.code )
                           return a.code < b.code;

                       return a.pos.x < b.pos.x;
                   } );

        for( const HIT& hit : hits )
        {
            BOOST_TEST_MESSAGE( wxString::Format( "hit %s at (%.3f, %.3f) layer %d: %s",
                                                  hit.item->GetSettingsKey(), toMm( hit.pos.x ),
                                                  toMm( hit.pos.y ), hit.layer,
                                                  hit.item->GetErrorMessage( false ) ) );
        }

        return hits;
    }

    SETTINGS_MANAGER       m_settingsManager;
    std::unique_ptr<BOARD> m_board;
};


int Count( const std::vector<RETURN_PATH_FIXTURE::HIT>& aHits, int aCode )
{
    return (int) std::count_if( aHits.begin(), aHits.end(),
                                [&]( const RETURN_PATH_FIXTURE::HIT& h ) { return h.code == aCode; } );
}


#define CHECK_AT( hit, xMm, yMm )                                                                  \
    do                                                                                             \
    {                                                                                              \
        BOOST_CHECK_SMALL( toMm( ( hit ).pos.x ) - ( xMm ), 0.05 );                                \
        BOOST_CHECK_SMALL( toMm( ( hit ).pos.y ) - ( yMm ), 0.05 );                                \
    } while( 0 )


// ---------------------------------------------------------------------------------------------
// Geometry helpers
// ---------------------------------------------------------------------------------------------

BOOST_FIXTURE_TEST_SUITE( DRCReturnPathGeometry, RETURN_PATH_FIXTURE )


BOOST_AUTO_TEST_CASE( DielectricGapFourLayer )
{
    Stackup( { 0.2, 1.0, 0.2 } );

    const BOARD_STACKUP stackup = m_board->GetStackupOrDefault();
    int                 in1Copper = 0;

    for( BOARD_STACKUP_ITEM* item : stackup.GetList() )
    {
        if( item->GetBrdLayerId() == In1_Cu )
            in1Copper = item->GetThickness();
    }

    BOOST_REQUIRE( in1Copper > 0 );

    BOOST_CHECK_EQUAL( RETURN_PATH::DielectricGap( stackup, F_Cu, In1_Cu ), mm( 0.2 ) );
    BOOST_CHECK_EQUAL( RETURN_PATH::DielectricGap( stackup, In1_Cu, F_Cu ), mm( 0.2 ) );
    BOOST_CHECK_EQUAL( RETURN_PATH::DielectricGap( stackup, B_Cu, In2_Cu ), mm( 0.2 ) );
    BOOST_CHECK_EQUAL( RETURN_PATH::DielectricGap( stackup, F_Cu, In2_Cu ), mm( 1.2 ) + in1Copper );
    BOOST_CHECK_EQUAL( RETURN_PATH::DielectricGap( stackup, F_Cu, F_Cu ), 0 );
}


BOOST_AUTO_TEST_CASE( PlaneFillNearMatchesClip )
{
    Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ), { BOX2D( VECTOR2D( 25, 18 ), VECTOR2D( 2, 4 ) ) } );

    RETURN_PATH::REFERENCE_PLANE plane( *m_board, In1_Cu, wxEmptyString );
    BOX2I box( pt( 20, 15 ), VECTOR2I( mm( 10 ), mm( 10 ) ) );

    BOOST_CHECK( !plane.IsEmpty() );
    BOOST_CHECK_CLOSE( areaMm2( plane.FillNear( box ) ), 92.0, 0.01 );
    BOOST_CHECK_CLOSE( areaMm2( plane.OuterNear( box ) ), 100.0, 0.01 );
}


BOOST_AUTO_TEST_CASE( PlaneNetPatternFilters )
{
    Zone( In1_Cu, 5, 5, 29.5, 35, wxS( "GND" ) );
    Zone( In1_Cu, 30.5, 5, 55, 35, wxS( "PWR" ) );

    BOX2I box( pt( 0, 0 ), VECTOR2I( mm( 60 ), mm( 40 ) ) );

    RETURN_PATH::REFERENCE_PLANE gnd( *m_board, In1_Cu, wxS( "GND" ) );
    RETURN_PATH::REFERENCE_PLANE any( *m_board, In1_Cu, wxEmptyString );
    RETURN_PATH::REFERENCE_PLANE wild( *m_board, In1_Cu, wxS( "G*" ) );

    BOOST_CHECK_CLOSE( areaMm2( gnd.FillNear( box ) ), 735.0, 0.01 );
    BOOST_CHECK_CLOSE( areaMm2( any.FillNear( box ) ), 1470.0, 0.01 );
    BOOST_CHECK_CLOSE( areaMm2( wild.FillNear( box ) ), 735.0, 0.01 );
}


BOOST_AUTO_TEST_CASE( UncoveredUnderCopper )
{
    Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ), { BOX2D( VECTOR2D( 25, 18 ), VECTOR2D( 2, 4 ) ) } );

    RETURN_PATH::REFERENCE_PLANE plane( *m_board, In1_Cu, wxEmptyString );
    SHAPE_POLY_SET gap = RETURN_PATH::UncoveredRegion( rect( 10, 19.9, 50, 20.1 ),
                                                       rect( 9.4, 19.3, 50.6, 20.7 ), plane );

    BOOST_REQUIRE( !gap.IsEmpty() );

    BOX2I bbox = gap.BBox();
    BOOST_CHECK_SMALL( toMm( bbox.GetLeft() ) - 25.0, 0.001 );
    BOOST_CHECK_SMALL( toMm( bbox.GetRight() ) - 27.0, 0.001 );
    BOOST_CHECK_SMALL( toMm( bbox.GetTop() ) - 19.3, 0.001 );
    BOOST_CHECK_SMALL( toMm( bbox.GetBottom() ) - 20.7, 0.001 );
}


// Q5: a hole in the plane inside the margin band but not under the copper is not flagged.
BOOST_AUTO_TEST_CASE( EnclosedVoidBesideCopperIgnored )
{
    Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ), { BOX2D( VECTOR2D( 25, 20.4 ), VECTOR2D( 2, 1.6 ) ) } );

    RETURN_PATH::REFERENCE_PLANE plane( *m_board, In1_Cu, wxEmptyString );
    SHAPE_POLY_SET gap = RETURN_PATH::UncoveredRegion( rect( 10, 19.9, 50, 20.1 ),
                                                       rect( 9.4, 19.3, 50.6, 20.7 ), plane );

    BOOST_CHECK( gap.IsEmpty() );
}


BOOST_AUTO_TEST_CASE( PlaneEdgeInsideBandFlagged )
{
    Zone( In1_Cu, 5, 5, 55, 20.5, wxS( "GND" ) );

    RETURN_PATH::REFERENCE_PLANE plane( *m_board, In1_Cu, wxEmptyString );
    SHAPE_POLY_SET gap = RETURN_PATH::UncoveredRegion( rect( 10, 19.9, 50, 20.1 ),
                                                       rect( 9.4, 19.3, 50.6, 20.7 ), plane );

    BOOST_REQUIRE( !gap.IsEmpty() );

    BOX2I bbox = gap.BBox();
    BOOST_CHECK_SMALL( toMm( bbox.GetTop() ) - 20.5, 0.001 );
    BOOST_CHECK_SMALL( toMm( bbox.GetBottom() ) - 20.7, 0.001 );
}


BOOST_AUTO_TEST_CASE( GroupTouchingMergesAdjacent )
{
    std::vector<SHAPE_POLY_SET> regions = { rect( 0, 0, 1, 1 ), rect( 1, 0, 2, 1 ), rect( 5, 5, 6, 6 ) };

    std::vector<std::vector<int>> groups = RETURN_PATH::GroupTouching( regions );

    BOOST_REQUIRE_EQUAL( groups.size(), 2 );
    BOOST_CHECK( groups[0] == std::vector<int>( { 0, 1 } ) );
    BOOST_CHECK( groups[1] == std::vector<int>( { 2 } ) );
}


BOOST_AUTO_TEST_SUITE_END()


// ---------------------------------------------------------------------------------------------
// Reference-layer resolution
// ---------------------------------------------------------------------------------------------

namespace
{

const std::vector<double> FOUR_LAYER = { 0.2, 1.0, 0.2 };

// F / In1 / In2 / In3 / In4 / B: h(In2,In1) = 0.3, h(In2,In4) = 0.5 + In3 copper
const std::vector<double> SIX_LAYER = { 0.1, 0.3, 0.2, 0.3, 0.1 };

std::vector<PCB_LAYER_ID> refs( const BOARD& aBoard, const PCB_TRACK* aTrack, const LSET& aExplicit = LSET() )
{
    return RETURN_PATH::ResolveReferences( aBoard, *aTrack, aTrack->GetLayer(), aExplicit );
}

} // namespace


BOOST_FIXTURE_TEST_SUITE( DRCReturnPathRefs, RETURN_PATH_FIXTURE )


BOOST_AUTO_TEST_CASE( MicrostripPicksNearestPlane )
{
    Stackup( FOUR_LAYER );
    Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    Zone( In2_Cu, 5, 5, 55, 35, wxS( "PWR" ) );
    PCB_TRACK* top = Track( F_Cu, 10, 20, 50, 20 );
    PCB_TRACK* bottom = Track( B_Cu, 10, 25, 50, 25 );

    BOOST_CHECK( refs( *m_board, top ) == std::vector<PCB_LAYER_ID>( { In1_Cu } ) );
    BOOST_CHECK( refs( *m_board, bottom ) == std::vector<PCB_LAYER_ID>( { In2_Cu } ) );
}


BOOST_AUTO_TEST_CASE( StriplinePicksBothPlanes )
{
    Stackup( SIX_LAYER );
    Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    Zone( In4_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    PCB_TRACK* track = Track( In2_Cu, 10, 20, 50, 20 );

    // zone-less In3 is skipped
    BOOST_CHECK( refs( *m_board, track ) == std::vector<PCB_LAYER_ID>( { In1_Cu, In4_Cu } ) );
}


BOOST_AUTO_TEST_CASE( LocalPourBecomesReference )
{
    Stackup( SIX_LAYER );
    Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    Zone( In4_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    PCB_TRACK* track = Track( In2_Cu, 10, 20, 50, 20 );

    ZONE* pour = Zone( In3_Cu, 8, 15, 52, 25, wxS( "GND" ) );
    BOOST_CHECK( refs( *m_board, track ) == std::vector<PCB_LAYER_ID>( { In1_Cu, In3_Cu } ) );

    m_board->Remove( pour );
    delete pour;

    Zone( In3_Cu, 5, 30, 55, 35, wxS( "GND" ) );     // not under the track
    BOOST_CHECK( refs( *m_board, track ) == std::vector<PCB_LAYER_ID>( { In1_Cu, In4_Cu } ) );
}


BOOST_AUTO_TEST_CASE( ProfileRowWins )
{
    Stackup( FOUR_LAYER );
    Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    Zone( In2_Cu, 5, 5, 55, 35, wxS( "PWR" ) );
    PCB_TRACK* track = Track( F_Cu, 10, 20, 50, 20 );

    DELAY_PROFILE_TRACK_PROPAGATION_ENTRY row;
    row.SetSignalLayer( F_Cu );
    row.SetTopReferenceLayer( UNDEFINED_LAYER );
    row.SetBottomReferenceLayer( In2_Cu );
    row.SetWidth( mm( 0.2 ) );

    TUNING_PROFILE profile;
    profile.m_ProfileName = wxS( "HS50" );
    profile.m_Type = TUNING_PROFILE::PROFILE_TYPE::SINGLE;
    profile.m_TrackPropagationEntries.push_back( row );
    m_board->GetProject()->GetProjectFile().TuningProfileParameters()->AddTuningProfile( std::move( profile ) );

    std::shared_ptr<NET_SETTINGS>& netSettings = m_board->GetDesignSettings().m_NetSettings;
    std::shared_ptr<NETCLASS>      hs = std::make_shared<NETCLASS>( wxS( "HS" ) );
    hs->SetTuningProfile( wxS( "HS50" ) );
    netSettings->SetNetclass( wxS( "HS" ), hs );
    netSettings->SetNetclassPatternAssignment( wxS( "SIG" ), wxS( "HS" ) );
    m_board->SynchronizeNetsAndNetClasses( false );

    BOOST_REQUIRE( track->GetEffectiveNetClass()->GetTuningProfile() == wxS( "HS50" ) );
    BOOST_CHECK( refs( *m_board, track ) == std::vector<PCB_LAYER_ID>( { In2_Cu } ) );
}


BOOST_AUTO_TEST_CASE( ExplicitLayersWin )
{
    Stackup( FOUR_LAYER );
    Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    PCB_TRACK* track = Track( F_Cu, 10, 20, 50, 20 );

    BOOST_CHECK( refs( *m_board, track, LSET( { In2_Cu } ) ) == std::vector<PCB_LAYER_ID>( { In2_Cu } ) );
}


BOOST_AUTO_TEST_CASE( NoPlaneNoReference )
{
    Stackup( FOUR_LAYER );
    PCB_TRACK* track = Track( F_Cu, 10, 20, 50, 20 );

    BOOST_CHECK( refs( *m_board, track ).empty() );
}


BOOST_AUTO_TEST_CASE( PrimaryIsNearest )
{
    Stackup( SIX_LAYER );

    const BOARD_STACKUP stackup = m_board->GetStackupOrDefault();

    BOOST_CHECK_EQUAL( RETURN_PATH::PrimaryReference( stackup, In2_Cu, { In1_Cu, In4_Cu } ), In1_Cu );
    BOOST_CHECK_EQUAL( RETURN_PATH::PrimaryReference( stackup, In2_Cu, {} ), UNDEFINED_LAYER );
}


BOOST_AUTO_TEST_CASE( ReferenceZoneAtFindsNet )
{
    Stackup( FOUR_LAYER );
    ZONE* gnd = Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ) );

    BOOST_CHECK( RETURN_PATH::ReferenceZoneAt( *m_board, In1_Cu, pt( 30, 20 ), wxEmptyString ) == gnd );
    BOOST_CHECK( RETURN_PATH::ReferenceZoneAt( *m_board, In1_Cu, pt( 30, 20 ), wxS( "GND" ) ) == gnd );
    BOOST_CHECK( RETURN_PATH::ReferenceZoneAt( *m_board, In1_Cu, pt( 30, 20 ), wxS( "PWR" ) ) == nullptr );
    BOOST_CHECK( RETURN_PATH::ReferenceZoneAt( *m_board, In2_Cu, pt( 30, 20 ), wxEmptyString ) == nullptr );
}


BOOST_AUTO_TEST_SUITE_END()


// ---------------------------------------------------------------------------------------------
// Shared with the impedance panel (feature 2's BOARD_IMPEDANCE adapter)
// ---------------------------------------------------------------------------------------------

namespace
{

/// Netclass HS (net SIG) linked to the single-ended 50 ohm tuning profile HS50, whose one row
/// is In2.Cu between aTop and aBottom.
void hsProfile( BOARD& aBoard, PCB_LAYER_ID aTop, PCB_LAYER_ID aBottom )
{
    DELAY_PROFILE_TRACK_PROPAGATION_ENTRY row;
    row.SetSignalLayer( In2_Cu );
    row.SetTopReferenceLayer( aTop );
    row.SetBottomReferenceLayer( aBottom );

    TUNING_PROFILE profile;
    profile.m_ProfileName = wxS( "HS50" );
    profile.m_Type = TUNING_PROFILE::PROFILE_TYPE::SINGLE;
    profile.m_TargetImpedance = 50.0;
    profile.m_EnableTimeDomainTuning = false;
    profile.m_ViaPropagationDelay = 0;
    profile.m_TrackPropagationEntries.push_back( row );
    profile.m_TrackPropagationEntriesMap[In2_Cu] = row;
    aBoard.GetProject()->GetProjectFile().TuningProfileParameters()->AddTuningProfile( std::move( profile ) );

    std::shared_ptr<NET_SETTINGS>& netSettings = aBoard.GetDesignSettings().m_NetSettings;
    std::shared_ptr<NETCLASS>      hs = std::make_shared<NETCLASS>( wxS( "HS" ) );
    hs->SetTuningProfile( wxS( "HS50" ) );
    netSettings->SetNetclass( wxS( "HS" ), hs );
    netSettings->SetNetclassPatternAssignment( wxS( "SIG" ), wxS( "HS" ) );
    aBoard.SynchronizeNetsAndNetClasses( false );
}


int copperThickness( const BOARD_STACKUP& aStackup, PCB_LAYER_ID aLayer )
{
    for( const BOARD_STACKUP_ITEM* item : aStackup.GetList() )
    {
        if( item->GetType() == BS_ITEM_TYPE_COPPER && item->GetBrdLayerId() == aLayer )
            return item->GetThickness();
    }

    return 0;
}

} // namespace


BOOST_FIXTURE_TEST_SUITE( DRCReturnPathImpedance, RETURN_PATH_FIXTURE )


// A profile the impedance panel computed (not typed in) gives the DRC its references, and the
// DRC's h is the height the panel's adapter analysed the row with.
BOOST_AUTO_TEST_CASE( ProfileFromImpedancePanelDrivesReferences )
{
    Stackup( SIX_LAYER );
    Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    Zone( In3_Cu, 8, 15, 52, 25, wxS( "GND" ) );     // a local pour: the plane fallback would take it
    Zone( In4_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    PCB_TRACK* track = Track( In2_Cu, 10, 20, 50, 20 );
    hsProfile( *m_board, In1_Cu, In4_Cu );

    PROJECT_FILE& file = m_board->GetProject()->GetProjectFile();
    file.m_ImpedanceData.Ensure( wxS( "HS50" ), true );
    BOOST_REQUIRE( !RecomputeImpedanceProfiles( *m_board ).empty() );

    const TUNING_PROFILE& profile = file.TuningProfileParameters()->GetTuningProfile( wxS( "HS50" ) );
    BOOST_REQUIRE_EQUAL( profile.m_TrackPropagationEntries.size(), 1 );
    BOOST_CHECK( profile.m_TrackPropagationEntries[0].GetWidth() > 0 );    // solved by the panel

    // The references the panel analyses the row with
    const IMPEDANCE_RECOMPUTE            recompute( *m_board );
    const std::vector<IMPEDANCE_ROW_JOB> jobs = recompute.PlanEvaluation( wxS( "HS50" ) );
    BOOST_REQUIRE_EQUAL( jobs.size(), 1 );
    BOOST_CHECK( jobs[0].Refs == REFERENCE_LAYERS( In1_Cu, In4_Cu ) );

    const BOARD_IMPEDANCE&          impedance = *recompute.Impedance();
    const std::vector<PCB_LAYER_ID> resolved =
            RETURN_PATH::ResolveReferences( impedance, *m_board, *track, In2_Cu, LSET() );

    BOOST_CHECK( resolved == std::vector<PCB_LAYER_ID>( { In1_Cu, In4_Cu } ) );
    BOOST_CHECK_EQUAL( RETURN_PATH::PrimaryReference( impedance, In2_Cu, resolved ), In1_Cu );

    // h: 0.3 mm up to In1; 0.2 + 0.3 mm and In3's copper down to In4
    const BOARD_STACKUP stackup = m_board->GetStackupOrDefault();
    const int           in3Copper = copperThickness( stackup, In3_Cu );
    BOOST_REQUIRE( in3Copper > 0 );

    BOOST_CHECK_EQUAL( impedance.GetDielectricHeight( In2_Cu, In1_Cu ), mm( 0.3 ) );
    BOOST_CHECK_EQUAL( impedance.GetDielectricHeight( In2_Cu, In4_Cu ), mm( 0.5 ) + in3Copper );
    BOOST_CHECK_EQUAL( RETURN_PATH::DielectricGap( stackup, In2_Cu, In1_Cu ), mm( 0.3 ) );
    BOOST_CHECK_EQUAL( RETURN_PATH::DielectricGap( stackup, In2_Cu, In4_Cu ), mm( 0.5 ) + in3Copper );
}


// A row that names no reference: the panel then models the adjacent copper layers (In1, In3),
// but In3 has no plane here, so the DRC keeps its nearest-plane fallback (plan, Change 2).
BOOST_AUTO_TEST_CASE( BlankProfileRowKeepsPlaneFallback )
{
    Stackup( SIX_LAYER );
    Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    Zone( In4_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    PCB_TRACK* track = Track( In2_Cu, 10, 20, 50, 20 );
    hsProfile( *m_board, UNDEFINED_LAYER, UNDEFINED_LAYER );

    const BOARD_IMPEDANCE impedance( *m_board );
    BOOST_REQUIRE( impedance.GetReferenceLayers( *track ) == REFERENCE_LAYERS( In1_Cu, In3_Cu ) );

    BOOST_CHECK( RETURN_PATH::ResolveReferences( impedance, *m_board, *track, In2_Cu, LSET() )
                 == std::vector<PCB_LAYER_ID>( { In1_Cu, In4_Cu } ) );
}


// The DRC takes the profile rows and h from the adapter it is given (one snapshot per run, as
// the panel does), not from the board behind it.
BOOST_AUTO_TEST_CASE( AdapterSnapshotIsTheSource )
{
    Stackup( SIX_LAYER );
    Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    Zone( In3_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    Zone( In4_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    PCB_TRACK* track = Track( In2_Cu, 10, 20, 50, 20 );
    hsProfile( *m_board, In1_Cu, In4_Cu );

    const BOARD_IMPEDANCE impedance( *m_board );

    // Edited after the snapshot: the row now names In3, and In4 becomes the nearer plane
    TUNING_PROFILE& profile =
            m_board->GetProject()->GetProjectFile().TuningProfileParameters()->GetTuningProfile( wxS( "HS50" ) );
    DELAY_PROFILE_TRACK_PROPAGATION_ENTRY row = profile.m_TrackPropagationEntries[0];
    row.SetBottomReferenceLayer( In3_Cu );
    SetProfileRow( profile, row );
    Stackup( { 0.1, 0.5, 0.1, 0.1, 0.1 } );

    BOOST_CHECK( RETURN_PATH::ResolveReferences( impedance, *m_board, *track, In2_Cu, LSET() )
                 == std::vector<PCB_LAYER_ID>( { In1_Cu, In4_Cu } ) );
    BOOST_CHECK_EQUAL( RETURN_PATH::PrimaryReference( impedance, In2_Cu, { In1_Cu, In4_Cu } ), In1_Cu );

    // A fresh look at the board sees both edits
    BOOST_CHECK( refs( *m_board, track ) == std::vector<PCB_LAYER_ID>( { In1_Cu, In3_Cu } ) );
    BOOST_CHECK_EQUAL( RETURN_PATH::PrimaryReference( m_board->GetStackupOrDefault(), In2_Cu, { In1_Cu, In4_Cu } ),
                       In4_Cu );
}


// h is the adapter's even for a stackup the impedance calculator has to clean up: a dielectric
// with a negative thickness (a hand-edited file) counts as 0, as in the panel.
BOOST_AUTO_TEST_CASE( HeightMatchesAdapterOnMalformedStackup )
{
    Stackup( FOUR_LAYER );

    BOARD_STACKUP& stackup = m_board->GetDesignSettings().GetStackupDescriptor();
    int            dielectric = 0;

    for( BOARD_STACKUP_ITEM* item : stackup.GetList() )
    {
        if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC && dielectric++ == 1 )
            item->SetThickness( -mm( 1.0 ) );       // the core between In1 and In2
    }

    const int in1Copper = copperThickness( stackup, In1_Cu );
    BOOST_REQUIRE( in1Copper > 0 );

    // F -> In2: 0.2 mm prepreg + In1's copper + the core counted as 0
    BOOST_CHECK_EQUAL( BOARD_IMPEDANCE::DielectricHeight( stackup, F_Cu, In2_Cu ), mm( 0.2 ) + in1Copper );
    BOOST_CHECK_EQUAL( RETURN_PATH::DielectricGap( stackup, F_Cu, In2_Cu ), mm( 0.2 ) + in1Copper );
    BOOST_CHECK_EQUAL( RETURN_PATH::DielectricGap( stackup, In1_Cu, In2_Cu ), 0 );
}


BOOST_AUTO_TEST_SUITE_END()


// ---------------------------------------------------------------------------------------------
// Gap check (provider)
// ---------------------------------------------------------------------------------------------

namespace
{

// "Split": GND zones (5,5)-(29.5,35) and (30.5,5)-(55,35) on In1.
void split( RETURN_PATH_FIXTURE& aFx, PCB_LAYER_ID aLayer = In1_Cu )
{
    aFx.Zone( aLayer, 5, 5, 29.5, 35, wxS( "GND" ) );
    aFx.Zone( aLayer, 30.5, 5, 55, 35, wxS( "GND" ) );
}

wxString detail( const RETURN_PATH_FIXTURE::HIT& aHit )
{
    return aHit.item->GetErrorMessage( false );
}

} // namespace


BOOST_FIXTURE_TEST_SUITE( DRCReturnPath, RETURN_PATH_FIXTURE )


BOOST_AUTO_TEST_CASE( NoRuleNoMarkers )
{
    Track( F_Cu, 10, 20, 50, 20 );
    split( *this );

    BOOST_CHECK_EQUAL( Count( Run( wxEmptyString ), DRCE_RETURN_PATH_GAP ), 0 );
}


BOOST_AUTO_TEST_CASE( SolidPlaneClean )
{
    Track( F_Cu, 10, 20, 50, 20 );
    Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ) );

    BOOST_CHECK_EQUAL( Count( Run( Rule( wxS( "(layer \"In1.Cu\")" ) ) ), DRCE_RETURN_PATH_GAP ), 0 );
}


BOOST_AUTO_TEST_CASE( SlotUnderTrackFlagged )
{
    Stackup( { 0.2, 1.0, 0.2 } );   // h(F,In1) = 0.2 -> margin 0.6
    PCB_TRACK* t = Track( F_Cu, 10, 20, 50, 20 );
    split( *this );

    auto hits = Run( Rule( wxS( "(layer \"In1.Cu\")" ) ) );

    BOOST_REQUIRE_EQUAL( Count( hits, DRCE_RETURN_PATH_GAP ), 1 );
    CHECK_AT( hits[0], 30.0, 20.0 );
    BOOST_CHECK_EQUAL( hits[0].layer, F_Cu );
    BOOST_CHECK( hits[0].item->GetMainItemID() == t->m_Uuid );
}


BOOST_AUTO_TEST_CASE( SplitToOtherNetFlagged )
{
    Track( F_Cu, 10, 20, 50, 20 );
    Zone( In1_Cu, 5, 5, 29.5, 35, wxS( "GND" ) );
    Zone( In1_Cu, 30.5, 5, 55, 35, wxS( "PWR" ) );

    auto hits = Run( Rule( wxS( "(layer \"In1.Cu\") (net \"GND\")" ) ) );

    BOOST_REQUIRE_EQUAL( Count( hits, DRCE_RETURN_PATH_GAP ), 1 );
    CHECK_AT( hits[0], 40.1, 20.0 );
}


BOOST_AUTO_TEST_CASE( SplitToOtherNetAnyNet )
{
    Track( F_Cu, 10, 20, 50, 20 );
    Zone( In1_Cu, 5, 5, 29.5, 35, wxS( "GND" ) );
    Zone( In1_Cu, 30.5, 5, 55, 35, wxS( "PWR" ) );

    auto hits = Run( Rule( wxS( "(layer \"In1.Cu\")" ) ) );

    BOOST_REQUIRE_EQUAL( Count( hits, DRCE_RETURN_PATH_GAP ), 1 );
    CHECK_AT( hits[0], 30.0, 20.0 );
}


BOOST_AUTO_TEST_CASE( VoidUnderTrackFlagged )
{
    Track( F_Cu, 10, 20, 50, 20 );
    Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ), { BOX2D( VECTOR2D( 25, 18 ), VECTOR2D( 2, 4 ) ) } );

    auto hits = Run( Rule( wxEmptyString ) );

    BOOST_REQUIRE_EQUAL( Count( hits, DRCE_RETURN_PATH_GAP ), 1 );
    CHECK_AT( hits[0], 26.0, 20.0 );
}


// Q5
BOOST_AUTO_TEST_CASE( VoidBesideTrackIgnored )
{
    Track( F_Cu, 10, 20, 50, 20 );
    Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ), { BOX2D( VECTOR2D( 25, 20.4 ), VECTOR2D( 2, 1.6 ) ) } );

    BOOST_CHECK_EQUAL( Count( Run( Rule( wxEmptyString ) ), DRCE_RETURN_PATH_GAP ), 0 );
}


BOOST_AUTO_TEST_CASE( MarginFollowsStackup )
{
    Track( F_Cu, 10, 20, 50, 20 );
    Zone( In1_Cu, 5, 5, 55, 20.5, wxS( "GND" ) );     // plane edge 0.4 mm from the copper

    BOOST_CHECK_EQUAL( Count( Run( Rule( wxEmptyString ) ), DRCE_RETURN_PATH_GAP ), 1 );         // 0.6
    BOOST_CHECK_EQUAL( Count( Run( Rule( wxS( "(margin_factor 2.5)" ) ) ), DRCE_RETURN_PATH_GAP ), 1 );
    BOOST_CHECK_EQUAL( Count( Run( Rule( wxS( "(margin_factor 1.5)" ) ) ), DRCE_RETURN_PATH_GAP ), 0 );
    BOOST_CHECK_EQUAL( Count( Run( Rule( wxS( "(margin 0.3mm)" ) ) ), DRCE_RETURN_PATH_GAP ), 0 );
    BOOST_CHECK_EQUAL( Count( Run( Rule( wxS( "(margin 0mm)" ) ) ), DRCE_RETURN_PATH_GAP ), 0 );

    Stackup( { 0.1, 1.0, 0.2 } );                     // h = 0.1 -> margin 0.3
    BOOST_CHECK_EQUAL( Count( Run( Rule( wxEmptyString ) ), DRCE_RETURN_PATH_GAP ), 0 );
}


// Review focus: the antipad of the track's own via must not be a gap.
BOOST_AUTO_TEST_CASE( OwnViaAntipadExempt )
{
    Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    Zone( In2_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    Track( F_Cu, 10, 20, 30, 20 );
    Via( 30, 20, wxS( "SIG" ) );
    Track( B_Cu, 30, 20, 50, 20 );

    BOOST_CHECK_EQUAL( Count( Run( Rule( wxEmptyString ) ), DRCE_RETURN_PATH_GAP ), 0 );
}


// Review focus: a curved track over a slot is flagged like a straight one.
BOOST_AUTO_TEST_CASE( ArcOverSlotFlagged )
{
    Arc( F_Cu, { 20, 20 }, { 30, 22 }, { 40, 20 } );
    split( *this );

    auto hits = Run( Rule( wxS( "(layer \"In1.Cu\")" ) ) );

    BOOST_REQUIRE_EQUAL( Count( hits, DRCE_RETURN_PATH_GAP ), 1 );
    BOOST_CHECK_SMALL( toMm( hits[0].pos.x ) - 30.0, 0.05 );
    BOOST_CHECK( toMm( hits[0].pos.y ) >= 21.5 && toMm( hits[0].pos.y ) <= 22.5 );
}


// Q2: a stripline needs both planes.
BOOST_AUTO_TEST_CASE( StriplineBothPlanes )
{
    Stackup( { 0.1, 0.3, 0.2, 0.3, 0.1 } );
    Track( In2_Cu, 10, 20, 50, 20 );
    Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    split( *this, In4_Cu );

    auto hits = Run( Rule( wxEmptyString ) );

    BOOST_REQUIRE_EQUAL( Count( hits, DRCE_RETURN_PATH_GAP ), 1 );
    CHECK_AT( hits[0], 30.0, 20.0 );
    BOOST_CHECK_MESSAGE( detail( hits[0] ).Contains( wxS( "In4.Cu" ) ), detail( hits[0] ) );

    BOOST_CHECK_EQUAL( Count( Run( Rule( wxS( "(layer \"In1.Cu\")" ) ) ), DRCE_RETURN_PATH_GAP ), 0 );
}


BOOST_AUTO_TEST_CASE( IgnoreSeverityRuleSilent )
{
    Track( F_Cu, 10, 20, 50, 20 );
    split( *this );

    auto hits = Run( Rule( wxS( "(layer \"In1.Cu\")" ), wxS( "(severity ignore)" ) ) );

    BOOST_CHECK_EQUAL( Count( hits, DRCE_RETURN_PATH_GAP ), 0 );
}


// Review focus: a layer the board doesn't have gives a visible marker, never a silent zero.
BOOST_AUTO_TEST_CASE( DisabledReferenceLayerReported )
{
    Track( F_Cu, 10, 20, 50, 20 );
    Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ) );

    auto hits = Run( Rule( wxS( "(layer \"In3.Cu\")" ) ) );

    BOOST_REQUIRE_EQUAL( Count( hits, DRCE_RETURN_PATH_GAP ), 1 );
    BOOST_CHECK_MESSAGE( detail( hits[0] ).Contains( wxS( "In3.Cu" ) ), detail( hits[0] ) );
    BOOST_CHECK_MESSAGE( detail( hits[0] ).Contains( wxS( "not enabled" ) ), detail( hits[0] ) );
}


BOOST_AUTO_TEST_CASE( NoPlaneFlagged )
{
    Track( F_Cu, 10, 20, 50, 20 );

    auto hits = Run( Rule( wxEmptyString ) );

    BOOST_REQUIRE_EQUAL( Count( hits, DRCE_RETURN_PATH_GAP ), 1 );
    BOOST_CHECK_MESSAGE( detail( hits[0] ).Contains( wxS( "no reference plane" ) ), detail( hits[0] ) );
}


// Review focus: zones not filled when DRC runs (refill unticked) use their outlines.
BOOST_AUTO_TEST_CASE( UnfilledZoneUsesOutline )
{
    Track( F_Cu, 10, 20, 50, 20 );
    split( *this );

    auto hits = Run( Rule( wxS( "(layer \"In1.Cu\")" ) ), false );

    BOOST_REQUIRE_EQUAL( Count( hits, DRCE_RETURN_PATH_GAP ), 1 );
    CHECK_AT( hits[0], 30.0, 20.0 );
}


BOOST_AUTO_TEST_CASE( MarkerShowsGapOutline )
{
    Track( F_Cu, 10, 20, 50, 20 );
    split( *this );

    auto hits = Run( Rule( wxS( "(layer \"In1.Cu\")" ) ) );

    BOOST_REQUIRE_EQUAL( Count( hits, DRCE_RETURN_PATH_GAP ), 1 );
    BOOST_CHECK_GE( hits[0].pathShapes, 4 );
}


BOOST_AUTO_TEST_SUITE_END()


// ---------------------------------------------------------------------------------------------
// Stitching at layer changes
// ---------------------------------------------------------------------------------------------

namespace
{

// 6 layers; In1 and In4 solid GND; SIG F (10,20)-(30,20), through via (30,20), B (30,20)-(50,20).
void sixLayerRoute( RETURN_PATH_FIXTURE& aFx, bool aBottomTrack = true )
{
    aFx.Stackup( { 0.1, 0.3, 0.2, 0.3, 0.1 } );
    aFx.Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    aFx.Zone( In4_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    aFx.Track( F_Cu, 10, 20, 30, 20 );

    if( aBottomTrack )
    {
        aFx.Via( 30, 20, wxS( "SIG" ) );
        aFx.Track( B_Cu, 30, 20, 50, 20 );
    }
}

// 4 layers; In1 solid GND, In2 solid PWR; the same SIG route.
void fourLayerRoute( RETURN_PATH_FIXTURE& aFx )
{
    aFx.Stackup( { 0.2, 1.0, 0.2 } );
    aFx.Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    aFx.Zone( In2_Cu, 5, 5, 55, 35, wxS( "PWR" ) );
    aFx.Track( F_Cu, 10, 20, 30, 20 );
    aFx.Via( 30, 20, wxS( "SIG" ) );
    aFx.Track( B_Cu, 30, 20, 50, 20 );
}

std::vector<RETURN_PATH_FIXTURE::HIT> stitchHits( const std::vector<RETURN_PATH_FIXTURE::HIT>& aHits )
{
    std::vector<RETURN_PATH_FIXTURE::HIT> out;

    for( const RETURN_PATH_FIXTURE::HIT& hit : aHits )
    {
        if( hit.code == DRCE_RETURN_PATH_STITCHING )
            out.push_back( hit );
    }

    return out;
}

const wxString STITCH_1MM = wxS( "(stitch_distance 1mm)" );

} // namespace


BOOST_FIXTURE_TEST_SUITE( DRCReturnPathStitch, RETURN_PATH_FIXTURE )


BOOST_AUTO_TEST_CASE( GndViaWithinDistanceClean )
{
    sixLayerRoute( *this );
    Via( 30, 20.9, wxS( "GND" ) );     // 0.9 mm away, off the SIG tracks

    BOOST_CHECK_EQUAL( Count( Run( Rule( STITCH_1MM ) ), DRCE_RETURN_PATH_STITCHING ), 0 );
}


BOOST_AUTO_TEST_CASE( GndViaTooFarFlagged )
{
    sixLayerRoute( *this );
    Via( 30, 23, wxS( "GND" ) );       // 3 mm away

    auto hits = stitchHits( Run( Rule( STITCH_1MM ) ) );

    BOOST_REQUIRE_EQUAL( hits.size(), 1 );
    CHECK_AT( hits[0], 30.0, 20.0 );
    BOOST_CHECK_MESSAGE( detail( hits[0] ).Contains( wxS( "In1.Cu" ) ), detail( hits[0] ) );
    BOOST_CHECK_MESSAGE( detail( hits[0] ).Contains( wxS( "In4.Cu" ) ), detail( hits[0] ) );
}


BOOST_AUTO_TEST_CASE( NoGndViaFlagged )
{
    sixLayerRoute( *this );

    auto hits = stitchHits( Run( Rule( STITCH_1MM ) ) );

    BOOST_REQUIRE_EQUAL( hits.size(), 1 );
    CHECK_AT( hits[0], 30.0, 20.0 );
}


BOOST_AUTO_TEST_CASE( ViaMissingOnePlaneIgnored )
{
    sixLayerRoute( *this );
    Via( 30, 20.9, wxS( "GND" ), F_Cu, In1_Cu );

    BOOST_CHECK_EQUAL( Count( Run( Rule( STITCH_1MM ) ), DRCE_RETURN_PATH_STITCHING ), 1 );
}


BOOST_AUTO_TEST_CASE( GndThPadCounts )
{
    sixLayerRoute( *this );
    ThPad( 30, 20.95, wxS( "GND" ) );

    BOOST_CHECK_EQUAL( Count( Run( Rule( STITCH_1MM ) ), DRCE_RETURN_PATH_STITCHING ), 0 );
}


BOOST_AUTO_TEST_CASE( SharedPlaneNeedsNoVia )
{
    sixLayerRoute( *this, false );
    Via( 30, 20, wxS( "SIG" ), F_Cu, In2_Cu );
    Track( In2_Cu, 30, 20, 50, 20 );

    BOOST_CHECK_EQUAL( Count( Run( Rule( STITCH_1MM ) ), DRCE_RETURN_PATH_STITCHING ), 0 );
}


BOOST_AUTO_TEST_CASE( NoStitchDistanceNoCheck )
{
    sixLayerRoute( *this );

    BOOST_CHECK_EQUAL( Count( Run( Rule( wxEmptyString ) ), DRCE_RETURN_PATH_STITCHING ), 0 );
}


BOOST_AUTO_TEST_CASE( DifferentPlaneNetsFlagged )
{
    fourLayerRoute( *this );

    auto hits = stitchHits( Run( Rule( STITCH_1MM ) ) );

    BOOST_REQUIRE_EQUAL( hits.size(), 1 );
    BOOST_CHECK_MESSAGE( detail( hits[0] ).Contains( wxS( "GND" ) ), detail( hits[0] ) );
    BOOST_CHECK_MESSAGE( detail( hits[0] ).Contains( wxS( "PWR" ) ), detail( hits[0] ) );
}


BOOST_AUTO_TEST_CASE( CapacitorBridgesPlanes )
{
    fourLayerRoute( *this );
    TwoPadPart( { 30, 20.9 }, wxS( "GND" ), { 30, 21.7 }, wxS( "PWR" ) );

    BOOST_CHECK_EQUAL( Count( Run( Rule( STITCH_1MM ) ), DRCE_RETURN_PATH_STITCHING ), 0 );
}


BOOST_AUTO_TEST_CASE( CapacitorTooFarFlagged )
{
    fourLayerRoute( *this );
    TwoPadPart( { 30, 23 }, wxS( "GND" ), { 30, 23.8 }, wxS( "PWR" ) );

    BOOST_CHECK_EQUAL( Count( Run( Rule( STITCH_1MM ) ), DRCE_RETURN_PATH_STITCHING ), 1 );
}


// Final review: the plane at the via is the highest-priority zone there, like the filler's.
// In2 is a GND pour with a higher-priority PWR island around the via, so F (GND on In1) to
// In2 (PWR) needs a capacitor; the GND via beside it is not enough.
BOOST_AUTO_TEST_CASE( HigherPriorityIslandDecidesPlaneNet )
{
    Stackup( { 0.2, 1.0, 0.2 } );
    Zone( In1_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    Zone( In2_Cu, 5, 5, 55, 35, wxS( "GND" ) );
    ZONE* island = Zone( In2_Cu, 20, 10, 40, 30, wxS( "PWR" ) );
    island->SetAssignedPriority( 1 );
    Track( F_Cu, 10, 20, 30, 20 );
    Via( 30, 20, wxS( "SIG" ) );
    Track( B_Cu, 30, 20, 50, 20 );
    Via( 30, 20.9, wxS( "GND" ) );

    auto hits = stitchHits( Run( Rule( STITCH_1MM ) ) );

    BOOST_REQUIRE_EQUAL( hits.size(), 1 );
    BOOST_CHECK_MESSAGE( detail( hits[0] ).Contains( wxS( "PWR" ) ), detail( hits[0] ) );
}


// Final review: a GND track changing layer at a GND via between two GND planes is its own
// stitch, even when the rule also matches GND.
BOOST_AUTO_TEST_CASE( PlaneNetViaStitchesItself )
{
    sixLayerRoute( *this, false );
    Track( F_Cu, 10, 25, 30, 25, wxS( "GND" ) );
    Via( 30, 25, wxS( "GND" ) );
    Track( B_Cu, 30, 25, 50, 25, wxS( "GND" ) );

    wxString rules = wxS( "(version 1)\n(rule rp (condition \"A.NetName == 'GND'\")\n"
                          "  (constraint return_path (stitch_distance 1mm)))\n" );

    BOOST_CHECK_EQUAL( Count( Run( rules ), DRCE_RETURN_PATH_STITCHING ), 0 );
}


BOOST_AUTO_TEST_SUITE_END()
