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

#include <project/xsignals_settings.h>


wxString XSIGNALS_SETTINGS::ModeToString( XSIGNALS_MODE aMode )
{
    switch( aMode )
    {
    case XSIGNALS_MODE::AUTO:   return wxS( "auto" );
    case XSIGNALS_MODE::MARKED: return wxS( "marked" );
    case XSIGNALS_MODE::OFF:
    default:                    return wxS( "off" );
    }
}


XSIGNALS_MODE XSIGNALS_SETTINGS::ModeFromString( const wxString& aMode )
{
    if( aMode.IsSameAs( wxS( "auto" ), false ) )
        return XSIGNALS_MODE::AUTO;

    if( aMode.IsSameAs( wxS( "marked" ), false ) )
        return XSIGNALS_MODE::MARKED;

    return XSIGNALS_MODE::OFF;
}


nlohmann::json XSIGNALS_SETTINGS::ToJson() const
{
    if( m_readOnly )
        return m_verbatim;

    if( m_Mode == XSIGNALS_MODE::OFF && m_ChainNames.empty() && m_Terminals.empty() )
        return nlohmann::json::object();

    nlohmann::json js = nlohmann::json::object();
    js["version"] = VERSION;
    js["mode"] = ModeToString( m_Mode ).ToStdString();

    nlohmann::json names = nlohmann::json::object();

    for( const auto& [net, chain] : m_ChainNames )
        names[net.ToStdString( wxConvUTF8 )] = chain.ToStdString( wxConvUTF8 );

    js["chain_names"] = names;

    nlohmann::json terminals = nlohmann::json::object();

    for( const auto& [chain, ends] : m_Terminals )
    {
        terminals[chain.ToStdString( wxConvUTF8 )] =
                nlohmann::json::array( { ends.first.ToStdString( wxConvUTF8 ),
                                         ends.second.ToStdString( wxConvUTF8 ) } );
    }

    js["terminals"] = terminals;

    return js;
}


void XSIGNALS_SETTINGS::FromJson( const nlohmann::json& aJson )
{
    m_Mode = XSIGNALS_MODE::OFF;
    m_ChainNames.clear();
    m_Terminals.clear();
    m_readOnly = false;
    m_verbatim = nlohmann::json();

    if( !aJson.is_object() )
        return;

    try
    {
        if( aJson.contains( "version" ) && aJson["version"].is_number_integer()
                && aJson["version"].get<int>() > VERSION )
        {
            m_readOnly = true;
            m_verbatim = aJson;
            return;
        }

        if( aJson.contains( "mode" ) && aJson["mode"].is_string() )
            m_Mode = ModeFromString( wxString::FromUTF8( aJson["mode"].get<std::string>() ) );

        if( aJson.contains( "chain_names" ) && aJson["chain_names"].is_object() )
        {
            for( auto it = aJson["chain_names"].begin(); it != aJson["chain_names"].end(); ++it )
            {
                if( !it.value().is_string() )
                    continue;

                wxString net = wxString::FromUTF8( it.key() );
                wxString chain = wxString::FromUTF8( it.value().get<std::string>() );

                if( !net.IsEmpty() && !chain.IsEmpty() )
                    m_ChainNames[net] = chain;
            }
        }

        if( aJson.contains( "terminals" ) && aJson["terminals"].is_object() )
        {
            for( auto it = aJson["terminals"].begin(); it != aJson["terminals"].end(); ++it )
            {
                const nlohmann::json& ends = it.value();

                if( !ends.is_array() || ends.size() != 2 || !ends[0].is_string() || !ends[1].is_string() )
                    continue;

                m_Terminals[wxString::FromUTF8( it.key() )] =
                        { wxString::FromUTF8( ends[0].get<std::string>() ),
                          wxString::FromUTF8( ends[1].get<std::string>() ) };
            }
        }
    }
    catch( ... )
    {
        // Malformed input never throws out of here; keep what was read so far.
    }
}


bool XSIGNALS_SETTINGS::operator==( const XSIGNALS_SETTINGS& aOther ) const
{
    return m_Mode == aOther.m_Mode && m_ChainNames == aOther.m_ChainNames && m_Terminals == aOther.m_Terminals
           && m_readOnly == aOther.m_readOnly && m_verbatim == aOther.m_verbatim;
}
