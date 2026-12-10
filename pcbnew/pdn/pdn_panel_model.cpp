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

#include <pdn/pdn_panel_model.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <regex>
#include <system_error>

#include <board.h>
#include <footprint.h>
#include <netinfo.h>
#include <pad.h>
#include <pdn/pdn_board_model.h>
#include <wx/translation.h>


namespace
{

const wxString DASH = wxString::FromUTF8( "—" );


/// aValue with three significant figures
wxString threeFigures( double aValue )
{
    if( std::isnan( aValue ) )
        return DASH;

    const double magnitude = std::abs( aValue );
    const int    decimals = magnitude > 0.0 ? std::max( 0, 2 - (int) std::floor( std::log10( magnitude ) + 1e-12 ) ) : 2;
    wxString     text = wxString::Format( wxS( "%.*f" ), decimals, aValue );

    // Rounding can add a digit (999.6 -> "1000"); that is still the right value
    return text;
}


wxString csvField( const wxString& aText )
{
    if( !aText.Contains( wxS( "," ) ) && !aText.Contains( wxS( "\"" ) ) )
        return aText;

    wxString quoted = aText;
    quoted.Replace( wxS( "\"" ), wxS( "\"\"" ) );
    return wxS( "\"" ) + quoted + wxS( "\"" );
}


wxString padList( const PDN_SINK_RESULT& aSink )
{
    wxString pads;

    for( const auto& [pad, volts] : aSink.m_PadVolts )
        pads += ( pads.IsEmpty() ? wxString() : wxString( wxS( " " ) ) ) + pad;

    return pads;
}

/// A number as C writes it, whatever LC_NUMERIC says (CSV must stay comma-separated)
wxString cNumber( double aValue, std::chars_format aFormat, int aPrecision )
{
    char buf[64];
    auto [end, ec] = std::to_chars( buf, buf + sizeof( buf ), aValue, aFormat, aPrecision );
    return ec == std::errc() ? wxString( buf, (size_t) ( end - buf ) ) : wxString();
}


/// A number as C reads it, whatever LC_NUMERIC says
std::optional<double> cDouble( const std::string& aText )
{
    double value = 0.0;
    auto [end, ec] = std::from_chars( aText.data(), aText.data() + aText.size(), value );

    if( ec != std::errc() )
        return std::nullopt;

    return value;
}

} // namespace


PDN_PANEL_MODEL::PDN_PANEL_MODEL( PDN_SETTINGS& aSettings ) :
        m_settings( [&aSettings]() -> PDN_SETTINGS& { return aSettings; } )
{
}


PDN_PANEL_MODEL::PDN_PANEL_MODEL( std::function<PDN_SETTINGS&()> aSettings ) :
        m_settings( std::move( aSettings ) )
{
}


void PDN_PANEL_MODEL::NoteBoardModified( const BOARD& aBoard )
{
    // Rules, clearances or the outline may have changed: the fills need a fresh check
    m_checkedNets.clear();
    CheckStackup( aBoard );
}


void PDN_PANEL_MODEL::CheckStackup( const BOARD& aBoard )
{
    if( m_result && m_result->m_StackupKey != PdnStackupKey( aBoard ) )
        m_stale = true;
}


void PDN_PANEL_MODEL::NoteSetupChange( int aAnalysis )
{
    if( m_result && aAnalysis == m_resultAnalysis )
        m_stale = true;

    if( m_running && ( m_runAnalysis < 0 || aAnalysis == m_runAnalysis ) )
        m_changedInRun = true;
}


bool PDN_PANEL_MODEL::NeedsZoneCheck( const std::set<int>& aNetCodes ) const
{
    return !std::includes( m_checkedNets.begin(), m_checkedNets.end(), aNetCodes.begin(), aNetCodes.end() );
}


void PDN_PANEL_MODEL::ZoneCheckDone( const std::set<int>& aNetCodes )
{
    m_checkedNets.insert( aNetCodes.begin(), aNetCodes.end() );
}


bool PDN_PANEL_MODEL::AddFromSelection( int aAnalysis, PDN_ROLE aRole, const std::vector<BOARD_ITEM*>& aItems,
                                        const BOARD& aBoard, wxString* aError )
{
    auto fail = [&]( const wxString& aMessage )
    {
        if( aError )
            *aError = aMessage;

        return false;
    };

    if( Settings().IsReadOnly() )
        return fail( _( "This project's IR-drop setup was written by a newer version and is read-only" ) );

    if( aAnalysis < 0 || aAnalysis >= (int) Settings().m_Analyses.size() )
        return fail( _( "No analysis is selected" ) );

    PDN_ANALYSIS_SETTINGS&          analysis = Settings().m_Analyses[aAnalysis];
    std::vector<PDN_PART_SETTINGS>& parts = aRole == PDN_ROLE::SOURCE ? analysis.m_Sources : analysis.m_Sinks;
    const NETINFO_ITEM*             net = aBoard.FindNet( analysis.m_Net );

    if( !net || net->GetNetCode() <= 0 )
        return fail( wxString::Format( _( "Net %s is not on the board" ), analysis.m_Net ) );

    // Footprint -> the pad numbers picked (empty = the whole footprint), in selection order
    std::vector<std::pair<const FOOTPRINT*, std::vector<wxString>>> picked;
    std::vector<wxString>                                           errors;

    auto pick = [&]( const FOOTPRINT* aFootprint ) -> std::vector<wxString>*
    {
        for( auto& [fp, pads] : picked )
        {
            if( fp == aFootprint )
                return &pads;
        }

        picked.push_back( { aFootprint, {} } );
        return &picked.back().second;
    };

    std::vector<const FOOTPRINT*> wholeFootprints;

    for( const BOARD_ITEM* item : aItems )
    {
        if( item->Type() == PCB_FOOTPRINT_T )
        {
            const FOOTPRINT* fp = static_cast<const FOOTPRINT*>( item );
            pick( fp );
            wholeFootprints.push_back( fp );
        }
        else if( item->Type() == PCB_PAD_T )
        {
            const PAD*       pad = static_cast<const PAD*>( item );
            const FOOTPRINT* fp = pad->GetParentFootprint();

            if( !fp )
                continue;

            if( pad->GetNetCode() != net->GetNetCode() )
            {
                errors.push_back( wxString::Format( _( "%s pad %s is not on %s" ), fp->GetReference(),
                                                    pad->GetNumber(), net->GetNetname() ) );
                continue;
            }

            std::vector<wxString>* pads = pick( fp );

            if( std::find( pads->begin(), pads->end(), pad->GetNumber() ) == pads->end() )
                pads->push_back( pad->GetNumber() );
        }
    }

    for( auto& [fp, pads] : picked )
    {
        const bool whole = std::find( wholeFootprints.begin(), wholeFootprints.end(), fp ) != wholeFootprints.end();
        auto       onNet = [&]( const PAD* aPad ) { return aPad->GetNetCode() == net->GetNetCode(); };

        if( whole )
            pads.clear();

        if( pads.empty() && !whole )
            continue;   // only off-net pads were picked; already reported

        if( std::none_of( fp->Pads().begin(), fp->Pads().end(), onNet ) )
        {
            errors.push_back( wxString::Format( _( "%s has no pads on %s" ), fp->GetReference(),
                                                net->GetNetname() ) );
            continue;
        }

        const wxString uuid = fp->m_Uuid.AsString();
        auto           existing = std::find_if( parts.begin(), parts.end(),
                                                [&]( const PDN_PART_SETTINGS& aPart ) { return aPart.m_Uuid == uuid; } );

        if( existing != parts.end() )
        {
            // Already there: picked pads join a pad list; a whole footprint stays whole
            if( !existing->m_Pads.empty() )
            {
                if( pads.empty() )
                {
                    existing->m_Pads.clear();
                }
                else
                {
                    for( const wxString& number : pads )
                    {
                        if( std::find( existing->m_Pads.begin(), existing->m_Pads.end(), number )
                            == existing->m_Pads.end() )
                        {
                            existing->m_Pads.push_back( number );
                        }
                    }
                }
            }

            continue;
        }

        PDN_PART_SETTINGS part;
        part.m_Ref = fp->GetReference();
        part.m_Uuid = uuid;
        part.m_Pads = pads;
        part.m_Value = aRole == PDN_ROLE::SOURCE ? GuessVoltage( net->GetNetname() ).value_or( 0.0 ) : 0.0;
        parts.push_back( part );
    }

    if( !errors.empty() )
        return fail( wxJoin( wxArrayString( errors.size(), errors.data() ), '\n', '\0' ) );

    return true;
}


int PDN_PANEL_MODEL::AddAnalysis( const BOARD& aBoard, const wxString& aNet )
{
    PDN_ANALYSIS_SETTINGS analysis;
    analysis.m_Name = aNet;
    analysis.m_Net = aNet;

    if( const NETINFO_ITEM* gnd = aBoard.FindNet( wxS( "GND" ) ); gnd && gnd->GetNetCode() > 0 && aNet != wxS( "GND" ) )
        analysis.m_ReturnNet = wxS( "GND" );

    Settings().m_Analyses.push_back( analysis );
    return (int) Settings().m_Analyses.size() - 1;
}


void PDN_PANEL_MODEL::BeginRun( int aAnalysis )
{
    m_running = true;
    m_runAnalysis = aAnalysis;
    m_changedInRun = false;
}


void PDN_PANEL_MODEL::SetResult( int aAnalysis, PDN_RESULT aResult )
{
    m_result = std::move( aResult );
    m_resultAnalysis = aAnalysis;
    m_stale = m_running && m_changedInRun;
    m_running = false;
    m_runAnalysis = -1;
    m_changedInRun = false;
}


void PDN_PANEL_MODEL::ClearResult()
{
    m_result.reset();
    m_resultAnalysis = -1;
    m_stale = false;
    m_running = false;
    m_runAnalysis = -1;
    m_changedInRun = false;
}


void PDN_PANEL_MODEL::NoteBoardChange( const std::vector<BOARD_ITEM*>& aItems )
{
    for( const BOARD_ITEM* item : aItems )
    {
        // Copper, footprints and the outline: the copper (or its next fill) no longer matches
        if( item && ( item->IsOnCopperLayer() || item->Type() == PCB_FOOTPRINT_T || item->IsOnLayer( Edge_Cuts ) ) )
        {
            m_checkedNets.clear();

            if( m_result )
                m_stale = true;

            if( m_running )
                m_changedInRun = true;

            return;
        }
    }
}


double PDN_PANEL_MODEL::nominalVolts() const
{
    double nominal = 0.0;

    if( m_result )
    {
        for( size_t s = 0; s < m_result->m_Sources.size(); ++s )
            nominal = s == 0 ? m_result->m_Sources[s].m_Volts : std::max( nominal, m_result->m_Sources[s].m_Volts );
    }

    return nominal;
}


std::vector<PDN_SINK_ROW> PDN_PANEL_MODEL::SinkRows() const
{
    std::vector<PDN_SINK_ROW> rows;

    if( !m_result )
        return rows;

    const double nominal = nominalVolts();

    for( const PDN_SINK_RESULT& sink : m_result->m_Sinks )
    {
        PDN_SINK_ROW row;
        row.m_Part = sink.m_Label;
        row.m_Pads = padList( sink );
        row.m_Current = FormatAmps( sink.m_Amps );
        row.m_WorstPad = sink.m_Connected ? sink.m_WorstPad : DASH;
        row.m_Volts = sink.m_Connected ? FormatVolts( sink.m_WorstVolts ) : DASH;
        row.m_Drop = sink.m_Connected ? FormatVolts( sink.m_DropVolts ) : DASH;
        row.m_DropPct = sink.m_Connected && nominal != 0.0
                                ? wxString::Format( wxS( "%.2f %%" ), 100.0 * sink.m_DropVolts / nominal )
                                : DASH;
        row.m_MinVolts = sink.m_MinVolts ? FormatVolts( *sink.m_MinVolts ) : DASH;
        row.m_Item = sink.m_Item;

        if( !sink.m_Connected )
            row.m_Status = _( "not connected" );
        else if( sink.m_Pass )
            row.m_Status = *sink.m_Pass ? wxS( "PASS" ) : wxS( "FAIL" );
        else
            row.m_Status = DASH;

        rows.push_back( row );
    }

    return rows;
}


wxString PDN_PANEL_MODEL::ToCsv() const
{
    wxString csv = wxS( "part,pads,current_a,worst_pad,worst_v,drop_mv,min_v,status\n" );

    if( !m_result )
        return csv;

    for( const PDN_SINK_RESULT& sink : m_result->m_Sinks )
    {
        wxString status;

        if( !sink.m_Connected )
            status = wxS( "not connected" );
        else if( sink.m_Pass )
            status = *sink.m_Pass ? wxS( "PASS" ) : wxS( "FAIL" );

        csv += csvField( sink.m_Label ) + wxS( "," ) + csvField( padList( sink ) ) + wxS( "," )
               + cNumber( sink.m_Amps, std::chars_format::general, 6 ) + wxS( "," )
               + ( sink.m_Connected ? csvField( sink.m_WorstPad ) : wxString() ) + wxS( "," )
               + ( sink.m_Connected ? cNumber( sink.m_WorstVolts, std::chars_format::fixed, 6 ) : wxString() )
               + wxS( "," )
               + ( sink.m_Connected ? cNumber( sink.m_DropVolts * 1e3, std::chars_format::fixed, 4 ) : wxString() )
               + wxS( "," )
               + ( sink.m_MinVolts ? cNumber( *sink.m_MinVolts, std::chars_format::general, 6 ) : wxString() )
               + wxS( "," ) + status + wxS( "\n" );
    }

    return csv;
}


std::optional<double> PDN_PANEL_MODEL::GuessVoltage( const wxString& aNetName )
{
    // The last path component, upper case: "/power/+3v3" -> "+3V3"
    std::string name = aNetName.AfterLast( '/' ).Upper().ToStdString();
    std::smatch match;

    // "3V3", "1V8", "P3V3_AUX": the V is the decimal point
    if( std::regex_search( name, match, std::regex( R"((\d+)V(\d+))" ) ) )
        return cDouble( match[1].str() + "." + match[2].str() );

    // "+3.3V", "+5V", "12V"
    if( std::regex_search( name, match, std::regex( R"((\d+(\.\d+)?)V)" ) ) )
        return cDouble( match[1].str() );

    return std::nullopt;
}


wxString PDN_PANEL_MODEL::FormatVolts( double aVolts )
{
    if( std::isnan( aVolts ) )
        return DASH;

    if( std::abs( aVolts ) >= 1.0 )
        return wxString::Format( wxS( "%.3f V" ), aVolts );

    return threeFigures( aVolts * 1e3 ) + wxS( " mV" );
}


wxString PDN_PANEL_MODEL::FormatAmps( double aAmps )
{
    if( std::isnan( aAmps ) )
        return DASH;

    if( std::abs( aAmps ) >= 1.0 )
        return threeFigures( aAmps ) + wxS( " A" );

    return threeFigures( aAmps * 1e3 ) + wxS( " mA" );
}


wxString PDN_PANEL_MODEL::FormatCurrentDensity( double aAmpsPerMm2 )
{
    if( std::isnan( aAmpsPerMm2 ) )
        return DASH;

    return threeFigures( aAmpsPerMm2 ) + wxString::FromUTF8( " A/mm²" );
}
