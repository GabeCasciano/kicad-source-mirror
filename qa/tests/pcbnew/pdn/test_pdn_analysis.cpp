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
 * @file test_pdn_analysis.cpp
 * kicad-custom PDN IR drop: settings in, sink table out (ports, return net, errors, cancel).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <algorithm>

#include <board.h>
#include <footprint.h>
#include <netinfo.h>
#include <pad.h>
#include <zone.h>

#include <pdn/pdn_analysis.h>

#include "pdn_test_utils.h"


namespace
{

constexpr double STRIP_DROP = 2.4571428571e-3;   // 5 squares of 35 um copper at 1 A
constexpr double PCT = 0.5;                       // BOOST_CHECK_CLOSE tolerance, percent


bool mentions( const std::vector<wxString>& aMessages, const wxString& aText )
{
    return std::any_of( aMessages.begin(), aMessages.end(),
                        [&]( const wxString& aMessage ) { return aMessage.Contains( aText ); } );
}


double padDrop( const PDN_RESULT& aResult, const wxString& aPad )
{
    BOOST_REQUIRE_EQUAL( aResult.m_Sinks.size(), 1u );

    for( const auto& [pad, volts] : aResult.m_Sinks.front().m_PadVolts )
    {
        if( pad == aPad )
            return 3.3 - volts;
    }

    BOOST_FAIL( "no pad " << aPad );
    return 0.0;
}


std::string dump( const std::vector<wxString>& aMessages )
{
    std::string out;

    for( const wxString& message : aMessages )
        out += message.ToStdString() + "; ";

    return out;
}

} // namespace


BOOST_AUTO_TEST_SUITE( PdnAnalysis )


BOOST_AUTO_TEST_CASE( StripBoardSinkVoltage )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    PDN_RESULT             result = PdnRun( *board, PDN_TEST::StripSettings( *board ) );

    BOOST_TEST_MESSAGE( "errors: " << dump( result.m_Errors ) << " warnings: " << dump( result.m_Warnings ) );
    BOOST_CHECK( result.m_Errors.empty() );
    BOOST_REQUIRE_EQUAL( result.m_Sinks.size(), 1u );

    const PDN_SINK_RESULT& sink = result.m_Sinks.front();
    BOOST_CHECK_EQUAL( sink.m_Label, wxS( "U2" ) );
    BOOST_CHECK( sink.m_Connected );
    BOOST_CHECK_EQUAL( sink.m_WorstPad, wxS( "1" ) );
    BOOST_CHECK_CLOSE( sink.m_DropVolts, STRIP_DROP, PCT );
    BOOST_CHECK_SMALL( sink.m_WorstVolts - 3.297543, 2e-5 );
    BOOST_CHECK( !sink.m_Pass.has_value() );

    BOOST_REQUIRE_EQUAL( result.m_Sources.size(), 1u );
    BOOST_CHECK_CLOSE( result.m_Sources.front().m_Amps, 1.0, 1e-7 );
    BOOST_CHECK_CLOSE( result.m_TotalAmps, 1.0, 1e-7 );
    BOOST_CHECK_CLOSE( result.m_LossWatts, STRIP_DROP, PCT );
    BOOST_CHECK( result.m_PowerField );
    BOOST_CHECK( !result.m_ReturnField );
    BOOST_CHECK_GT( result.m_Unknowns, 0u );
    BOOST_CHECK_EQUAL( result.m_MaxJLayer, F_Cu );
}


BOOST_AUTO_TEST_CASE( ThermalReliefRaisesDrop )
{
    std::unique_ptr<BOARD> full = PDN_TEST::MakeStripBoard( ZONE_CONNECTION::FULL );
    std::unique_ptr<BOARD> thermal = PDN_TEST::MakeStripBoard( ZONE_CONNECTION::THERMAL );

    PDN_RESULT fullResult = PdnRun( *full, PDN_TEST::StripSettings( *full ) );
    PDN_RESULT thermalResult = PdnRun( *thermal, PDN_TEST::StripSettings( *thermal ) );

    BOOST_REQUIRE_EQUAL( fullResult.m_Sinks.size(), 1u );
    BOOST_REQUIRE_EQUAL( thermalResult.m_Sinks.size(), 1u );
    BOOST_TEST_MESSAGE( "thermal drop " << thermalResult.m_Sinks[0].m_DropVolts * 1e3 << " mV" );
    BOOST_CHECK_GT( thermalResult.m_Sinks[0].m_DropVolts, fullResult.m_Sinks[0].m_DropVolts * 1.01 );
}


BOOST_AUTO_TEST_CASE( ViaBoardOneAndFour )
{
    std::unique_ptr<BOARD> one = PDN_TEST::MakeViaBoard( 1 );
    PDN_RESULT             oneResult = PdnRun( *one, PDN_TEST::StripSettings( *one ) );

    BOOST_TEST_MESSAGE( "errors: " << dump( oneResult.m_Errors ) );
    BOOST_REQUIRE_EQUAL( oneResult.m_Sinks.size(), 1u );
    BOOST_CHECK_CLOSE( oneResult.m_Sinks[0].m_DropVolts, 1.33879e-3, PCT );

    std::unique_ptr<BOARD> four = PDN_TEST::MakeViaBoard( 4 );
    PDN_RESULT             fourResult = PdnRun( *four, PDN_TEST::StripSettings( *four ) );

    BOOST_REQUIRE_EQUAL( fourResult.m_Sinks.size(), 1u );
    BOOST_CHECK_CLOSE( fourResult.m_Sinks[0].m_DropVolts, 0.334698e-3, PCT );
    BOOST_REQUIRE_EQUAL( fourResult.m_Barrels.size(), 4u );

    for( const PDN_BARREL_RESULT& barrel : fourResult.m_Barrels )
        BOOST_CHECK_CLOSE( barrel.m_Amps, 0.25, 1.0 );
}


BOOST_AUTO_TEST_CASE( ReturnNetAddsGroundDrop )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeReturnStripBoard();
    PDN_ANALYSIS_SETTINGS  settings = PDN_TEST::StripSettings( *board );

    PDN_RESULT ideal = PdnRun( *board, settings );
    BOOST_REQUIRE_EQUAL( ideal.m_Sinks.size(), 1u );
    BOOST_CHECK_SMALL( ideal.m_Sinks[0].m_WorstVolts - 3.297543, 2e-5 );
    BOOST_CHECK( !ideal.m_ReturnField );

    settings.m_ReturnNet = wxS( "GND" );
    PDN_RESULT withReturn = PdnRun( *board, settings );

    BOOST_TEST_MESSAGE( "errors: " << dump( withReturn.m_Errors ) );
    BOOST_CHECK( withReturn.m_Errors.empty() );
    BOOST_REQUIRE_EQUAL( withReturn.m_Sinks.size(), 1u );
    BOOST_CHECK_SMALL( withReturn.m_Sinks[0].m_WorstVolts - 3.295086, 2e-5 );
    BOOST_CHECK_CLOSE( withReturn.m_Sinks[0].m_DropVolts, 2 * STRIP_DROP, PCT );
    BOOST_CHECK( withReturn.m_ReturnField );
    BOOST_CHECK_CLOSE( withReturn.m_LossWatts, 2 * STRIP_DROP, PCT );
}


BOOST_AUTO_TEST_CASE( MultiPadSinkEqualSplit )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeTwoPadSinkBoard();
    PDN_RESULT             result = PdnRun( *board, PDN_TEST::StripSettings( *board ) );

    BOOST_REQUIRE_EQUAL( result.m_Sinks.size(), 1u );
    BOOST_CHECK_EQUAL( result.m_Sinks[0].m_PadVolts.size(), 2u );
    BOOST_CHECK_CLOSE( padDrop( result, wxS( "1" ) ), 1.2040e-3, PCT );
    BOOST_CHECK_CLOSE( padDrop( result, wxS( "2" ) ), 1.8060e-3, PCT );
    BOOST_CHECK_EQUAL( result.m_Sinks[0].m_WorstPad, wxS( "2" ) );
}


BOOST_AUTO_TEST_CASE( PadsListLimitsTerminals )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeTwoPadSinkBoard();
    PDN_ANALYSIS_SETTINGS  settings = PDN_TEST::StripSettings( *board );
    settings.m_Sinks[0].m_Pads = { wxS( "1" ) };

    PDN_RESULT result = PdnRun( *board, settings );

    BOOST_REQUIRE_EQUAL( result.m_Sinks.size(), 1u );
    BOOST_CHECK_EQUAL( result.m_Sinks[0].m_PadVolts.size(), 1u );
    BOOST_CHECK_CLOSE( padDrop( result, wxS( "1" ) ), 1.2040e-3, PCT );
}


BOOST_AUTO_TEST_CASE( TemperatureScalesResistivity )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    PDN_ANALYSIS_SETTINGS  settings = PDN_TEST::StripSettings( *board );
    settings.m_TemperatureC = 70.0;

    PDN_RESULT result = PdnRun( *board, settings );

    BOOST_REQUIRE_EQUAL( result.m_Sinks.size(), 1u );
    BOOST_CHECK_CLOSE( result.m_Sinks[0].m_DropVolts, STRIP_DROP * 1.1965, PCT );
}


BOOST_AUTO_TEST_CASE( MinVoltsPassFail )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    PDN_ANALYSIS_SETTINGS  settings = PDN_TEST::StripSettings( *board );

    settings.m_Sinks[0].m_MinVolts = 3.298;
    PDN_RESULT failing = PdnRun( *board, settings );
    BOOST_REQUIRE_EQUAL( failing.m_Sinks.size(), 1u );
    BOOST_REQUIRE( failing.m_Sinks[0].m_Pass.has_value() );
    BOOST_CHECK( !*failing.m_Sinks[0].m_Pass );

    settings.m_Sinks[0].m_MinVolts = 3.297;
    PDN_RESULT passing = PdnRun( *board, settings );
    BOOST_REQUIRE_EQUAL( passing.m_Sinks.size(), 1u );
    BOOST_REQUIRE( passing.m_Sinks[0].m_Pass.has_value() );
    BOOST_CHECK( *passing.m_Sinks[0].m_Pass );

    settings.m_Sinks[0].m_MinVolts.reset();
    PDN_RESULT unset = PdnRun( *board, settings );
    BOOST_REQUIRE_EQUAL( unset.m_Sinks.size(), 1u );
    BOOST_CHECK( !unset.m_Sinks[0].m_Pass.has_value() );
}


BOOST_AUTO_TEST_CASE( MissingPartReported )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    PDN_ANALYSIS_SETTINGS  settings = PDN_TEST::StripSettings( *board );
    settings.m_Sinks[0] = PDN_TEST::Part( *board, wxS( "U9" ), 1.0 );

    PDN_RESULT result;
    BOOST_CHECK_NO_THROW( result = PdnRun( *board, settings ) );

    BOOST_CHECK( mentions( result.m_Errors, wxS( "U9" ) ) );
    BOOST_REQUIRE_EQUAL( result.m_Sources.size(), 1u );
    BOOST_CHECK_EQUAL( result.m_Sources[0].m_Label, wxS( "U1" ) );
}


BOOST_AUTO_TEST_CASE( UuidBeatsReference )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    PDN_ANALYSIS_SETTINGS  settings = PDN_TEST::StripSettings( *board );

    for( FOOTPRINT* fp : board->Footprints() )
    {
        if( fp->GetReference() == wxS( "U2" ) )
            fp->SetReference( wxS( "U7" ) );
    }

    PDN_RESULT result = PdnRun( *board, settings );

    BOOST_TEST_MESSAGE( "errors: " << dump( result.m_Errors ) << " warnings: " << dump( result.m_Warnings ) );
    BOOST_REQUIRE_EQUAL( result.m_Sinks.size(), 1u );
    BOOST_CHECK_CLOSE( result.m_Sinks[0].m_DropVolts, STRIP_DROP, PCT );
    BOOST_CHECK( mentions( result.m_Warnings, wxS( "U2" ) ) );
    BOOST_CHECK( mentions( result.m_Warnings, wxS( "U7" ) ) );
}


BOOST_AUTO_TEST_CASE( PartWithoutNetPadsReported )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    NETINFO_ITEM*          gnd = new NETINFO_ITEM( board.get(), wxS( "GND" ) );
    board->Add( gnd );
    PDN_TEST::AddSmdPad( *board, wxS( "U5" ), VECTOR2D( 26, 5 ), VECTOR2D( 1, 1 ), B_Cu, gnd->GetNetCode() );

    PDN_ANALYSIS_SETTINGS settings = PDN_TEST::StripSettings( *board );
    settings.m_Sinks.push_back( PDN_TEST::Part( *board, wxS( "U5" ), 1.0 ) );

    PDN_RESULT result = PdnRun( *board, settings );

    BOOST_CHECK( mentions( result.m_Errors, wxS( "U5 has no pads on +3V3" ) ) );
    BOOST_CHECK_EQUAL( result.m_Sinks.size(), 1u );
}


BOOST_AUTO_TEST_CASE( ZeroCurrentSinkRefused )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    PDN_RESULT             result = PdnRun( *board, PDN_TEST::StripSettings( *board, 0.0 ) );

    BOOST_TEST_MESSAGE( "errors: " << dump( result.m_Errors ) );
    BOOST_CHECK( mentions( result.m_Errors, wxS( "set a current" ) ) );
}


BOOST_AUTO_TEST_CASE( StaleZonesWarn )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    board->Zones().front()->SetNeedRefill( true );

    PDN_RESULT result = PdnRun( *board, PDN_TEST::StripSettings( *board ) );

    BOOST_TEST_MESSAGE( "warnings: " << dump( result.m_Warnings ) );
    BOOST_CHECK( mentions( result.m_Warnings, wxS( "Zones not refilled" ) ) );
}


BOOST_AUTO_TEST_CASE( CancelStopsRun )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    PDN_RESULT             result = PdnRun( *board, PDN_TEST::StripSettings( *board ),
                                            []( double ) { return false; } );

    BOOST_CHECK( result.m_Cancelled );
    BOOST_CHECK( result.m_Sinks.empty() );
}


BOOST_AUTO_TEST_CASE( PlaneBoardHasNoMeshWarnings )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakePlaneBoard();
    PDN_RESULT             result = PdnRun( *board, PDN_TEST::PlaneSettings( *board ) );

    BOOST_TEST_MESSAGE( "errors: " << dump( result.m_Errors ) << " warnings: " << dump( result.m_Warnings ) );
    BOOST_CHECK( result.m_Errors.empty() );
    BOOST_CHECK( result.m_Warnings.empty() );
}


BOOST_AUTO_TEST_CASE( MeshSizeHasFloor )
{
    PDN_ANALYSIS_SETTINGS settings;
    settings.m_MeshMaxEdgeMm = 0.001;

    BOOST_CHECK_CLOSE( PdnOptionsFromSettings( settings ).m_Mesh.m_MaxEdgeMm, PDN_MIN_MESH_MM, 1e-9 );
}


BOOST_AUTO_TEST_CASE( OversizeMeshRefused )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    PDN_PREPARED           prepared = PdnPrepare( *board, PDN_TEST::StripSettings( *board ) );
    prepared.m_Options.m_MaxTriangles = 100;

    PDN_RESULT result = PdnCompute( prepared );

    BOOST_TEST_MESSAGE( "errors: " << dump( result.m_Errors ) );
    BOOST_CHECK( mentions( result.m_Errors, wxS( "larger mesh size" ) ) );
    BOOST_CHECK( !result.m_PowerField );
    BOOST_CHECK( result.m_Sinks.empty() );
}


BOOST_AUTO_TEST_CASE( ComputeSurvivesOutOfMemory )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    PDN_PREPARED           prepared = PdnPrepare( *board, PDN_TEST::StripSettings( *board ) );

    PDN_RESULT result = PdnCompute( prepared,
                                    []( double aFraction )
                                    {
                                        if( aFraction > 0.5 )
                                            throw std::bad_alloc();

                                        return true;
                                    } );

    BOOST_TEST_MESSAGE( "errors: " << dump( result.m_Errors ) );
    BOOST_CHECK( !result.m_Cancelled );
    BOOST_CHECK( mentions( result.m_Errors, wxS( "memory" ) ) );
    BOOST_CHECK( !result.m_PowerField );
}


BOOST_AUTO_TEST_CASE( ReturnNetSameAsPowerRefused )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    PDN_ANALYSIS_SETTINGS  settings = PDN_TEST::StripSettings( *board );
    settings.m_ReturnNet = settings.m_Net;

    PDN_RESULT result = PdnRun( *board, settings );

    BOOST_TEST_MESSAGE( "errors: " << dump( result.m_Errors ) );
    BOOST_CHECK( mentions( result.m_Errors, wxS( "return net" ) ) );
    BOOST_CHECK( result.m_Sinks.empty() );
}


BOOST_AUTO_TEST_CASE( ZeroVoltSourceRefused )
{
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    PDN_ANALYSIS_SETTINGS  settings = PDN_TEST::StripSettings( *board );
    BOOST_REQUIRE_EQUAL( settings.m_Sources.size(), 1u );
    settings.m_Sources[0].m_Value = 0.0;

    PDN_RESULT result = PdnRun( *board, settings );

    BOOST_TEST_MESSAGE( "errors: " << dump( result.m_Errors ) );
    BOOST_CHECK( mentions( result.m_Errors, wxS( "set a voltage" ) ) );
    BOOST_CHECK( result.m_Sinks.empty() );
}


BOOST_AUTO_TEST_CASE( MaxCurrentDensityIsMeshIndependent )
{
    // A 10 mm strip at 1 A carries |J| = I / (w t) = 1 / (10 * 0.035) = 2.857 A/mm2.
    {
        std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
        PDN_RESULT             result = PdnRun( *board, PDN_TEST::StripSettings( *board ) );
        BOOST_CHECK_CLOSE( result.m_MaxJ, 1.0 / ( 10.0 * 0.035 ), 2.0 );
    }

    // On the plane board the worst single triangle sits at a pad corner, where |J| is singular
    // and grows as the mesh is refined. The headline maximum must not.
    std::unique_ptr<BOARD> board = PDN_TEST::MakePlaneBoard();
    PDN_ANALYSIS_SETTINGS  settings = PDN_TEST::PlaneSettings( *board );
    std::vector<double>    maxJ;

    for( double h : { 0.5, 0.25 } )
    {
        settings.m_MeshMaxEdgeMm = h;
        PDN_RESULT result = PdnRun( *board, settings );

        BOOST_TEST_MESSAGE( "h " << h << ": max |J| " << result.m_MaxJ << " A/mm2 at (" << result.m_MaxJPos.x
                                 << ", " << result.m_MaxJPos.y << ")" );
        maxJ.push_back( result.m_MaxJ );
    }

    BOOST_CHECK_CLOSE( maxJ[1], maxJ[0], 5.0 );
}


BOOST_AUTO_TEST_CASE( CurrentDensityScaleTopsAtHeadlinePeak )
{
    // The |J| colour scale ends at the averaged peak the summary reports, so single corner
    // triangles (singular, far above it) saturate instead of washing the rest of the map out
    std::unique_ptr<BOARD> board = PDN_TEST::MakePlaneBoard();
    PDN_RESULT             result = PdnRun( *board, PDN_TEST::PlaneSettings( *board ) );
    BOOST_REQUIRE( result.m_PowerField );

    double rawMax = 0.0;

    for( const PDN_FIELD::LAYER& layer : result.m_PowerField->m_Layers )
    {
        for( double j : layer.m_TriJ )
        {
            if( !std::isnan( j ) )
                rawMax = std::max( rawMax, j );
        }
    }

    const auto [lo, hi] = result.m_PowerField->Range( PDN_QUANTITY::CURRENT_DENSITY );
    BOOST_TEST_MESSAGE( "raw max " << rawMax << ", scale " << lo << ".." << hi << ", headline " << result.m_MaxJ );
    BOOST_CHECK_LT( result.m_MaxJ, rawMax );
    BOOST_CHECK_CLOSE( hi, result.m_MaxJ, 1e-6 );
}


BOOST_AUTO_TEST_CASE( DeclinedRefillWarns )
{
    // The panel's own fill check found the zone out of date and the refill was declined
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    ZONE*                  zone = board->Zones().front();
    BOOST_REQUIRE( !zone->NeedRefill() );

    const std::vector<KIID> declined = { zone->m_Uuid };
    PDN_RESULT result = PdnCompute( PdnPrepare( *board, PDN_TEST::StripSettings( *board ), &declined ) );

    BOOST_TEST_MESSAGE( "warnings: " << dump( result.m_Warnings ) );
    BOOST_CHECK( mentions( result.m_Warnings, wxS( "Zones not refilled" ) ) );
}


BOOST_AUTO_TEST_CASE( CheckedFillsReplaceRefillFlag )
{
    // A checked fill that matched the board is up to date, whatever the zone's flag says
    std::unique_ptr<BOARD> board = PDN_TEST::MakeStripBoard();
    board->Zones().front()->SetNeedRefill( true );

    const std::vector<KIID> none;
    PDN_PREPARED prepared = PdnPrepare( *board, PDN_TEST::StripSettings( *board ), &none );

    BOOST_CHECK( !mentions( prepared.m_Warnings, wxS( "Zones not refilled" ) ) );
}

BOOST_AUTO_TEST_SUITE_END()
