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
 * kicad-custom: syntax of the return_path custom-rule constraint (rule parser and the
 * graphical rule editor's round trip).
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <base_units.h>
#include <board.h>
#include <board_design_settings.h>
#include <reporter.h>
#include <drc/drc_item.h>
#include <drc/drc_rule.h>
#include <drc/drc_rule_parser.h>
#include <drc/rule_editor/drc_re_rule_loader.h>
#include <drc/rule_editor/drc_re_rule_saver.h>


namespace
{

std::vector<std::shared_ptr<DRC_RULE>> parse( const wxString& aText, WX_STRING_REPORTER& aReporter )
{
    std::vector<std::shared_ptr<DRC_RULE>> rules;
    DRC_RULES_PARSER                       parser( aText, wxS( "test" ) );

    parser.Parse( rules, &aReporter );
    return rules;
}


wxString ruleWith( const wxString& aConstraint )
{
    return wxString::Format( wxS( "(version 1) (rule rp (condition \"A.NetClass == 'HS'\") %s)" ),
                             aConstraint );
}


const wxString FULL_SYNTAX =
        wxS( "(version 1) (rule rp (condition \"A.NetClass == 'HS'\")\n"
             "    (constraint return_path (layer \"In1.Cu\") (layer \"In2.Cu\") (net \"GND*\")\n"
             "                            (margin_factor 2.5) (stitch_distance 1mm)))" );

} // namespace


BOOST_AUTO_TEST_SUITE( DRCReturnPathRules )


BOOST_AUTO_TEST_CASE( ParsesFullSyntax )
{
    WX_STRING_REPORTER rep;
    auto               rules = parse( FULL_SYNTAX, rep );

    BOOST_REQUIRE_EQUAL( rules.size(), 1 );

    std::optional<DRC_CONSTRAINT> c = rules[0]->FindConstraint( RETURN_PATH_CONSTRAINT );

    BOOST_REQUIRE( c );
    BOOST_CHECK( c->m_ReferenceLayers == LSET( { In1_Cu, In2_Cu } ) );
    BOOST_CHECK_EQUAL( c->m_ReferenceNet, wxS( "GND*" ) );
    BOOST_CHECK_CLOSE( c->m_ReturnMarginFactor, 2.5, 1e-9 );
    BOOST_CHECK_EQUAL( c->m_ReturnMargin, -1 );
    BOOST_CHECK_EQUAL( c->m_StitchDistance, pcbIUScale.mmToIU( 1.0 ) );
    BOOST_CHECK_MESSAGE( !rep.HasMessageOfSeverity( RPT_SEVERITY_ERROR ), rep.GetMessages() );
}


BOOST_AUTO_TEST_CASE( DefaultsWhenBare )
{
    WX_STRING_REPORTER rep;
    auto               rules = parse( ruleWith( wxS( "(constraint return_path)" ) ), rep );

    BOOST_REQUIRE_EQUAL( rules.size(), 1 );

    std::optional<DRC_CONSTRAINT> c = rules[0]->FindConstraint( RETURN_PATH_CONSTRAINT );

    BOOST_REQUIRE( c );
    BOOST_CHECK( c->m_ReferenceLayers.none() );
    BOOST_CHECK( c->m_ReferenceNet.IsEmpty() );
    BOOST_CHECK_EQUAL( c->m_ReturnMargin, -1 );
    BOOST_CHECK_CLOSE( c->m_ReturnMarginFactor, 3.0, 1e-9 );
    BOOST_CHECK_EQUAL( c->m_StitchDistance, 0 );
    BOOST_CHECK_MESSAGE( !rep.HasMessageOfSeverity( RPT_SEVERITY_ERROR ), rep.GetMessages() );
}


BOOST_AUTO_TEST_CASE( AbsoluteMargin )
{
    WX_STRING_REPORTER rep;
    auto rules = parse( ruleWith( wxS( "(constraint return_path (margin 0.3mm))" ) ), rep );

    BOOST_REQUIRE_EQUAL( rules.size(), 1 );

    std::optional<DRC_CONSTRAINT> c = rules[0]->FindConstraint( RETURN_PATH_CONSTRAINT );

    BOOST_REQUIRE( c );
    BOOST_CHECK_EQUAL( c->m_ReturnMargin, pcbIUScale.mmToIU( 0.3 ) );
    BOOST_CHECK_MESSAGE( !rep.HasMessageOfSeverity( RPT_SEVERITY_ERROR ), rep.GetMessages() );
}


// Q1: upstream v11's syntax is a subset of ours.
BOOST_AUTO_TEST_CASE( UpstreamSyntaxParses )
{
    WX_STRING_REPORTER rep;
    auto rules = parse( ruleWith( wxS( "(constraint return_path (layer \"B.Cu\") (net \"GND\"))" ) ),
                        rep );

    BOOST_REQUIRE_EQUAL( rules.size(), 1 );

    std::optional<DRC_CONSTRAINT> c = rules[0]->FindConstraint( RETURN_PATH_CONSTRAINT );

    BOOST_REQUIRE( c );
    BOOST_CHECK( c->m_ReferenceLayers == LSET( { B_Cu } ) );
    BOOST_CHECK_EQUAL( c->m_ReferenceNet, wxS( "GND" ) );
    BOOST_CHECK_MESSAGE( !rep.HasMessageOfSeverity( RPT_SEVERITY_ERROR ), rep.GetMessages() );
}


// upstream #25845: a misspelled layer must not silently disable the check.
BOOST_AUTO_TEST_CASE( BadLayerIsError )
{
    WX_STRING_REPORTER rep;
    parse( ruleWith( wxS( "(constraint return_path (layer \"In9.Cuu\"))" ) ), rep );

    BOOST_CHECK( rep.HasMessageOfSeverity( RPT_SEVERITY_ERROR ) );
    BOOST_CHECK_MESSAGE( rep.GetMessages().Contains( wxS( "Unrecognized layer" ) ), rep.GetMessages() );
}


BOOST_AUTO_TEST_CASE( UnknownOptionIsError )
{
    WX_STRING_REPORTER rep;
    parse( ruleWith( wxS( "(constraint return_path (foo 1))" ) ), rep );

    BOOST_CHECK( rep.HasMessageOfSeverity( RPT_SEVERITY_ERROR ) );
}


BOOST_AUTO_TEST_CASE( MarginAndFactorExclusive )
{
    WX_STRING_REPORTER rep;
    parse( ruleWith( wxS( "(constraint return_path (margin 0.3mm) (margin_factor 2))" ) ), rep );

    BOOST_CHECK( rep.HasMessageOfSeverity( RPT_SEVERITY_ERROR ) );
}


BOOST_AUTO_TEST_CASE( MinMaxRejected )
{
    WX_STRING_REPORTER rep;
    parse( ruleWith( wxS( "(constraint return_path (min 1mm))" ) ), rep );

    BOOST_CHECK( rep.HasMessageOfSeverity( RPT_SEVERITY_ERROR ) );
}


// Opening the rules in 10.0's graphical rule editor and saving must keep the text.
BOOST_AUTO_TEST_CASE( RuleEditorKeepsText )
{
    DRC_RULE_LOADER                        loader;
    std::vector<DRC_RE_LOADED_PANEL_ENTRY> entries = loader.LoadFromString( FULL_SYNTAX );

    BOOST_REQUIRE_EQUAL( entries.size(), 1 );
    BOOST_CHECK_EQUAL( entries[0].panelType, CUSTOM_RULE );

    DRC_RULE_SAVER saver;
    wxString       saved = saver.GenerateRulesText( entries );

    BOOST_CHECK_MESSAGE( saved.Contains( wxS( "(margin_factor 2.5)" ) ), saved );
    BOOST_CHECK_MESSAGE( saved.Contains( wxS( "(stitch_distance 1mm)" ) ), saved );
}


BOOST_AUTO_TEST_CASE( ItemsRegistered )
{
    std::shared_ptr<DRC_ITEM> gap = DRC_ITEM::Create( DRCE_RETURN_PATH_GAP );

    BOOST_REQUIRE( gap );
    BOOST_CHECK_EQUAL( gap->GetSettingsKey(), wxS( "return_path_gap" ) );
    BOOST_CHECK_EQUAL( gap->GetErrorText( false ), wxS( "Return path gap" ) );

    std::shared_ptr<DRC_ITEM> stitch = DRC_ITEM::Create( wxS( "return_path_stitching" ) );

    BOOST_REQUIRE( stitch );
    BOOST_CHECK_EQUAL( stitch->GetErrorCode(), DRCE_RETURN_PATH_STITCHING );
    BOOST_CHECK_EQUAL( stitch->GetErrorText( false ), wxS( "Missing return-path stitching" ) );
}


// Q4: warnings by default.
BOOST_AUTO_TEST_CASE( DefaultSeverityWarning )
{
    BOARD board;

    BOOST_CHECK_EQUAL( board.GetDesignSettings().GetSeverity( DRCE_RETURN_PATH_GAP ), RPT_SEVERITY_WARNING );
    BOOST_CHECK_EQUAL( board.GetDesignSettings().GetSeverity( DRCE_RETURN_PATH_STITCHING ),
                       RPT_SEVERITY_WARNING );
}


BOOST_AUTO_TEST_CASE( ItemsHaveSeverityControls )
{
    bool haveGap = false;
    bool haveStitch = false;

    for( const RC_ITEM& item : DRC_ITEM::GetItemsWithSeverities() )
    {
        haveGap |= item.GetErrorCode() == DRCE_RETURN_PATH_GAP;
        haveStitch |= item.GetErrorCode() == DRCE_RETURN_PATH_STITCHING;
    }

    BOOST_CHECK( haveGap );
    BOOST_CHECK( haveStitch );
}


BOOST_AUTO_TEST_SUITE_END()
