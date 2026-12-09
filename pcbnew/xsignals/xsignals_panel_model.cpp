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

#include <xsignals/xsignals_panel_model.h>

#include <algorithm>

#include <wx/intl.h>
#include <wx/tokenzr.h>

#include <board.h>
#include <footprint.h>
#include <netinfo.h>
#include <pad.h>
#include <xsignals/net_chain_builder.h>


XSIGNALS_PANEL_MODEL::XSIGNALS_PANEL_MODEL( BOARD& aBoard, const XSIGNALS_SETTINGS& aSettings ) :
        m_board( aBoard ),
        m_settings( aSettings )
{
    rebuild();
}


void XSIGNALS_PANEL_MODEL::SetMode( XSIGNALS_MODE aMode )
{
    m_settings.m_Mode = aMode;
    rebuild();
}


bool XSIGNALS_PANEL_MODEL::Rename( const wxString& aChain, const wxString& aNewName, wxString* aError )
{
    auto fail = [&]( const wxString& aMsg )
    {
        if( aError )
            *aError = aMsg;

        return false;
    };

    const NET_CHAIN* chain = m_preview.Find( aChain );

    if( !chain || chain->members.empty() )
        return fail( wxString::Format( _( "No net chain '%s'." ), aChain ) );

    if( aNewName.IsEmpty() )
        return fail( _( "A net chain name cannot be empty." ) );

    for( wxUniChar c : aNewName )
    {
        if( wxIsspace( c ) || c == '\'' || c == '"' )
            return fail( wxString::Format( _( "'%s': a net chain name cannot contain spaces or quotes." ),
                                           aNewName ) );
    }

    if( aNewName == aChain )
        return true;

    if( const NET_CHAIN* other = m_preview.Find( aNewName ); other && other != chain )
        return fail( wxString::Format( _( "Another net chain is already called '%s'." ), aNewName ) );

    std::vector<wxString> memberNames;

    for( NETINFO_ITEM* net : chain->members )
    {
        memberNames.push_back( net->GetNetname() );
        m_settings.m_ChainNames.erase( net->GetNetname() );
    }

    std::sort( memberNames.begin(), memberNames.end() );
    m_settings.m_ChainNames[memberNames.front()] = aNewName;

    if( auto it = m_settings.m_Terminals.find( aChain ); it != m_settings.m_Terminals.end() )
    {
        std::pair<wxString, wxString> ends = it->second;
        m_settings.m_Terminals.erase( it );
        m_settings.m_Terminals[aNewName] = ends;
    }

    rebuild();
    return true;
}


bool XSIGNALS_PANEL_MODEL::SetEnds( const wxString& aChain, const wxString& aText, wxString* aError )
{
    auto fail = [&]( const wxString& aMsg )
    {
        if( aError )
            *aError = aMsg;

        return false;
    };

    const NET_CHAIN* chain = m_preview.Find( aChain );

    if( !chain )
        return fail( wxString::Format( _( "No net chain '%s'." ), aChain ) );

    if( aText.Strip( wxString::both ).IsEmpty() )
    {
        m_settings.m_Terminals.erase( aChain );
        rebuild();
        return true;
    }

    std::vector<wxString> names;
    wxStringTokenizer     tokens( aText, wxS( "," ) );

    while( tokens.HasMoreTokens() )
    {
        wxString name = tokens.GetNextToken().Strip( wxString::both );

        if( !name.IsEmpty() )
            names.push_back( name );
    }

    if( names.size() != 2 )
        return fail( _( "Enter two pads as REF.PAD, for example 'U1.3, U2.7'." ) );

    if( names[0] == names[1] )
        return fail( wxString::Format( _( "'%s' is given twice; enter two pads." ), names[0] ) );

    for( const wxString& name : names )
    {
        wxString         ref = name.BeforeFirst( '.' ).Strip( wxString::both );
        wxString         number = name.AfterFirst( '.' ).Strip( wxString::both );
        const FOOTPRINT* fp = ref.IsEmpty() ? nullptr : m_board.FindFootprintByReference( ref );
        const PAD*       pad = ( fp && !number.IsEmpty() ) ? fp->FindPadByNumber( number ) : nullptr;

        if( !pad )
            return fail( wxString::Format( _( "Pad '%s' not found (enter REF.PAD)." ), name ) );

        bool onChain = std::any_of( chain->members.begin(), chain->members.end(),
                                    [&]( NETINFO_ITEM* aNet )
                                    {
                                        return aNet == pad->GetNet();
                                    } );

        if( !onChain )
            return fail( wxString::Format( _( "Pad '%s' is not on net chain '%s'." ), name, aChain ) );
    }

    m_settings.m_Terminals[aChain] = { names[0], names[1] };
    rebuild();
    return true;
}


std::optional<NET_CHAIN_TOTALS> XSIGNALS_PANEL_MODEL::Totals( const NET_CHAIN& aChain ) const
{
    // The totals read the board's chains (ends on the nets, bridges by chain name), so only a
    // chain the board already has as previewed gets one.
    const NET_CHAIN* built = m_board.GetNetChains().Find( aChain.name );

    if( !built || built->members != aChain.members || built->terminalA != aChain.terminalA
        || built->terminalB != aChain.terminalB || built->bridges.size() != aChain.bridges.size() )
    {
        return std::nullopt;
    }

    for( size_t ii = 0; ii < aChain.bridges.size(); ++ii )
    {
        const NET_CHAIN_BRIDGE& a = built->bridges[ii];
        const NET_CHAIN_BRIDGE& b = aChain.bridges[ii];

        if( a.footprint != b.footprint || a.padA != b.padA || a.padB != b.padB )
            return std::nullopt;
    }

    return ComputeNetChainTotals( m_board, *built );
}


void XSIGNALS_PANEL_MODEL::rebuild()
{
    m_preview = NET_CHAIN_BUILDER::Build( m_board, m_settings );
}
