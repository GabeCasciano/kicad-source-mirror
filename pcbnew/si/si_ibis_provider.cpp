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

#include <si/si_ibis_provider.h>

#include <wx/filename.h>
#include <wx/intl.h>

#include <common.h>
#include <json_common.h>
#include <kiface_ids.h>
#include <kiway.h>
#include <paths.h>
#include <project.h>

#include <si/si_spice_client.h>


wxString SiResolveIbisPath( const wxString& aFile, const PROJECT& aProject )
{
    wxFileName fn( ExpandEnvVarSubstitutions( aFile, &aProject ) );

    if( !fn.IsAbsolute() )
        fn.MakeAbsolute( aProject.GetProjectPath() );

    return fn.GetFullPath();
}


SI_KIWAY_IBIS_PROVIDER::SI_KIWAY_IBIS_PROVIDER( KIWAY& aKiway, const PROJECT& aProject ) :
        m_kiway( aKiway ),
        m_project( aProject )
{
}


std::optional<SI_SUBCKT> SI_KIWAY_IBIS_PROVIDER::Subckt( const SI_IBIS_REF& aRef, const wxString& aPin, bool aDriver,
                                                         bool aInverted, double aDelay, double aDuration,
                                                         wxString* aError ) const
{
    auto fail = [&]( const wxString& aMessage ) -> std::optional<SI_SUBCKT>
    {
        if( aError )
            *aError = aMessage;

        return std::nullopt;
    };

    wxFileName cacheDir;
    cacheDir.AssignDir( PATHS::GetUserCachePath() );
    cacheDir.AppendDir( wxT( "si" ) );

    if( !cacheDir.DirExists() )
        cacheDir.Mkdir( wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL );

    nlohmann::json request = { { "file", std::string( SiResolveIbisPath( aRef.file, m_project ).ToUTF8() ) },
                               { "component", std::string( aRef.component.ToUTF8() ) },
                               { "pin", std::string( aPin.ToUTF8() ) },
                               { "model", std::string( aRef.model.ToUTF8() ) },
                               { "role", aDriver ? "driver" : "receiver" },
                               { "corner", std::string( aRef.corner.ToUTF8() ) },
                               { "inverted", aInverted },
                               { "delay", aDelay },
                               { "duration", aDuration },
                               { "cache_dir", std::string( cacheDir.GetFullPath().ToUTF8() ) } };
    const std::string key = request.dump();

    {
        std::lock_guard<std::mutex> lock( m_mutex );
        auto                        it = m_cache.find( key );

        if( it != m_cache.end() )
            return it->second;
    }

    SI_IBIS_SUBCKT_FN fn = nullptr;

    try
    {
        if( KIFACE* eeschema = m_kiway.KiFACE( KIWAY::FACE_SCH ) )
            fn = reinterpret_cast<SI_IBIS_SUBCKT_FN>( eeschema->IfaceOrAddress( KIFACE_SI_IBIS_SUBCKT ) );
    }
    catch( ... )
    {
        fn = nullptr;
    }

    if( !fn )
        return fail( _( "The schematic editor's simulator (for IBIS models) could not be loaded." ) );

    std::string responseText;
    fn( key, responseText );

    try
    {
        nlohmann::json response = nlohmann::json::parse( responseText );

        if( !response.value( "ok", false ) )
            return fail( wxString::FromUTF8( response.value( "message", std::string( "IBIS model failed." ) ) ) );

        SI_SUBCKT subckt;
        subckt.name = response.at( "subckt_name" ).get<std::string>();
        subckt.text = response.at( "subckt" ).get<std::string>();

        std::lock_guard<std::mutex> lock( m_mutex );
        m_cache[key] = subckt;
        return subckt;
    }
    catch( const std::exception& )
    {
        return fail( _( "The IBIS service returned no subcircuit." ) );
    }
}
