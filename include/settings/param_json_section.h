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


#ifndef PARAM_JSON_SECTION_H
#define PARAM_JSON_SECTION_H

#include <functional>
#include <string>

#include <settings/json_settings_internals.h>
#include <settings/parameters.h>


/**
 * A whole top-level section of a settings file, read and written as one JSON value.
 *
 * The getter returns null when the section should not be in the file at all: then the key is
 * removed from the stored JSON rather than written as null, so a file that never had the section
 * is left byte-for-byte as it was.  Arrays inside the section are replaced whole on save (unlike
 * objects, which JSON_SETTINGS merges into the file's original contents).
 */
class PARAM_JSON_SECTION : public PARAM_BASE
{
public:
    PARAM_JSON_SECTION( const std::string& aKey, std::function<nlohmann::json()> aGetter,
                        std::function<void( const nlohmann::json& )> aSetter ) :
            PARAM_BASE( aKey, false ),
            m_getter( std::move( aGetter ) ),
            m_setter( std::move( aSetter ) )
    {
        wxASSERT_MSG( aKey.find( '.' ) == std::string::npos, wxS( "top-level keys only" ) );
    }

    void Load( const JSON_SETTINGS& aSettings, bool aResetIfMissing = true ) const override
    {
        if( std::optional<nlohmann::json> value = aSettings.GetJson( m_path ) )
            m_setter( *value );
        else if( aResetIfMissing )
            m_setter( nlohmann::json() );
    }

    void Store( JSON_SETTINGS* aSettings ) const override
    {
        nlohmann::json value = m_getter();

        if( value.is_null() )
            aSettings->Internals()->erase( m_path );
        else
            aSettings->Set<nlohmann::json>( m_path, std::move( value ) );
    }

    void SetDefault() override { m_setter( nlohmann::json() ); }

    bool MatchesFile( const JSON_SETTINGS& aSettings ) const override
    {
        if( std::optional<nlohmann::json> value = aSettings.GetJson( m_path ) )
            return *value == m_getter();

        return m_getter().is_null();
    }

private:
    std::function<nlohmann::json()>              m_getter;
    std::function<void( const nlohmann::json& )> m_setter;
};

#endif // PARAM_JSON_SECTION_H
