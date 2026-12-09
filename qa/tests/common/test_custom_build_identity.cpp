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
 * kicad-custom: the build identifies as kicad-custom and keeps its settings, data and cache
 * apart from upstream KiCad's, while keeping the upstream version number.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <build_version.h>
#include <paths.h>
#include <tool/actions.h>

#include <wx/utils.h>

#include <map>


namespace
{
/// Clears the path-override environment variables for one test and puts them back after.
struct CLEAN_PATH_ENV
{
    CLEAN_PATH_ENV()
    {
        for( const wxString& name : { wxS( "KICAD_CONFIG_HOME" ), wxS( "KICAD_DOCUMENTS_HOME" ),
                                      wxS( "KICAD_CACHE_HOME" ) } )
        {
            wxString value;

            if( wxGetEnv( name, &value ) )
                m_saved[name] = value;

            wxUnsetEnv( name );
        }
    }

    ~CLEAN_PATH_ENV()
    {
        for( const wxString& name : { wxS( "KICAD_CONFIG_HOME" ), wxS( "KICAD_DOCUMENTS_HOME" ),
                                      wxS( "KICAD_CACHE_HOME" ) } )
        {
            if( auto it = m_saved.find( name ); it != m_saved.end() )
                wxSetEnv( name, it->second );
            else
                wxUnsetEnv( name );
        }
    }

    std::map<wxString, wxString> m_saved;
};
} // namespace


BOOST_FIXTURE_TEST_SUITE( CustomBuildIdentity, CLEAN_PATH_ENV )


BOOST_AUTO_TEST_CASE( ConfigFolderIsKicadCustom )
{
    const wxString path = PATHS::CalculateUserSettingsPath( true, false );
    BOOST_TEST_INFO( "settings path: " << path );
    BOOST_CHECK( path.EndsWith( wxS( "/kicad-custom/" ) + GetMajorMinorVersion() ) );
}


BOOST_AUTO_TEST_CASE( DataAndCacheFoldersAreKicadCustom )
{
    const wxString folder = wxS( "/kicad-custom/" ) + GetMajorMinorVersion();

    BOOST_TEST_INFO( "plugins path: " << PATHS::GetUserPluginsPath() );
    BOOST_CHECK( PATHS::GetUserPluginsPath().Contains( folder + wxS( "/" ) ) );

    BOOST_TEST_INFO( "cache path: " << PATHS::GetUserCachePath() );
    BOOST_CHECK( PATHS::GetUserCachePath().Contains( folder ) );
}


BOOST_AUTO_TEST_CASE( EnvOverrideStillWins )
{
    wxSetEnv( wxS( "KICAD_CONFIG_HOME" ), wxS( "/tmp/kc-test" ) );

    BOOST_CHECK_EQUAL( PATHS::CalculateUserSettingsPath( true, true ),
                       wxS( "/tmp/kc-test/" ) + GetMajorMinorVersion() );
}


// KICAD_DOCUMENTS_HOME and KICAD_CACHE_HOME name a base folder; kicad-custom keeps its own
// "kicad-custom/<version>" folder inside it (upstream: "kicad/<version>"), so both builds can be
// pointed at the same base side by side.  (KICAD_CONFIG_HOME, above, is used as is, as upstream.)
BOOST_AUTO_TEST_CASE( DocumentsHomeOverrideKeepsKicadCustomFolder )
{
    wxSetEnv( wxS( "KICAD_DOCUMENTS_HOME" ), wxS( "/tmp/kc-docs" ) );

    BOOST_CHECK_EQUAL( PATHS::GetUserPluginsPath(),
                       wxS( "/tmp/kc-docs/kicad-custom/" ) + GetMajorMinorVersion() + wxS( "/plugins" ) );
    BOOST_CHECK_EQUAL( PATHS::GetDefault3rdPartyPath(),
                       wxS( "/tmp/kc-docs/kicad-custom/" ) + GetMajorMinorVersion() + wxS( "/3rdparty/" ) );
}


BOOST_AUTO_TEST_CASE( CacheHomeOverrideKeepsKicadCustomFolder )
{
    wxSetEnv( wxS( "KICAD_CACHE_HOME" ), wxS( "/tmp/kc-cache" ) );

    BOOST_CHECK_EQUAL( PATHS::GetUserCachePath(),
                       wxS( "/tmp/kc-cache/kicad-custom/" ) + GetMajorMinorVersion() + wxS( "/" ) );
}


BOOST_AUTO_TEST_CASE( VersionKeepsUpstreamNumberWithCustomSuffix )
{
    BOOST_TEST_INFO( "build version: " << GetBuildVersion() );
    BOOST_TEST_INFO( "upstream version: " << GetMajorMinorPatchVersion() );
    BOOST_CHECK( GetBuildVersion().StartsWith( GetMajorMinorPatchVersion() + wxS( "-" ) ) );
    BOOST_CHECK( GetBuildVersion().EndsWith( wxS( "-custom" ) ) );
}


BOOST_AUTO_TEST_CASE( InstanceCheckerStaysShared )
{
    // Shared with upstream on purpose: both apps then refuse to open the same file at once.
    BOOST_CHECK( PATHS::GetInstanceCheckerPath().Contains( wxS( "org.kicad.kicad" ) ) );
    BOOST_CHECK( !PATHS::GetInstanceCheckerPath().Contains( wxS( "kicad-custom" ) ) );
}


BOOST_AUTO_TEST_CASE( ProductName )
{
    BOOST_CHECK_EQUAL( GetProductName(), wxS( "KiCad Custom" ) );
}


BOOST_AUTO_TEST_CASE( AboutTitles )
{
    BOOST_CHECK_EQUAL( BrandAboutTitle( wxS( "KiCad PCB Editor" ) ), wxS( "KiCad Custom PCB Editor" ) );
    BOOST_CHECK_EQUAL( BrandAboutTitle( wxS( "KiCad" ) ), wxS( "KiCad Custom" ) );
    BOOST_CHECK_EQUAL( BrandAboutTitle( wxS( "KiCad Custom" ) ), wxS( "KiCad Custom" ) );
    BOOST_CHECK_EQUAL( BrandAboutTitle( wxS( "KiCad Custom PCB Editor" ) ),
                       wxS( "KiCad Custom PCB Editor" ) );
    BOOST_CHECK_EQUAL( BrandAboutTitle( wxS( "KiCadette" ) ), wxS( "KiCadette" ) );
    BOOST_CHECK_EQUAL( BrandAboutTitle( wxS( "\u00c9diteur de PCB" ) ), wxS( "\u00c9diteur de PCB" ) );
    BOOST_CHECK_EQUAL( BrandAboutTitle( wxEmptyString ), wxEmptyString );

    // The word "KiCad" anywhere in the title, so translated titles and "About KiCad" (and its
    // translations) name the product too
    BOOST_CHECK_EQUAL( BrandAboutTitle( wxS( "About KiCad" ) ), wxS( "About KiCad Custom" ) );
    BOOST_CHECK_EQUAL( BrandAboutTitle( wxS( "About KiCad Custom" ) ), wxS( "About KiCad Custom" ) );
    BOOST_CHECK_EQUAL( BrandAboutTitle( wxS( "\u00dcber KiCad" ) ), wxS( "\u00dcber KiCad Custom" ) );
    BOOST_CHECK_EQUAL( BrandAboutTitle( wxS( "KiCad \u306b\u3064\u3044\u3066" ) ),
                       wxS( "KiCad Custom \u306b\u3064\u3044\u3066" ) );
    BOOST_CHECK_EQUAL( BrandAboutTitle( wxS( "Tietoja KiCad:ist\u00e4" ) ),
                       wxS( "Tietoja KiCad Custom:ist\u00e4" ) );
    // ... but not inside a longer word (an inflected form): that stays as translated
    BOOST_CHECK_EQUAL( BrandAboutTitle( wxS( "O KiCadu" ) ), wxS( "O KiCadu" ) );
}


BOOST_AUTO_TEST_CASE( AboutMenuItemNamesTheProduct )
{
    BOOST_CHECK_EQUAL( ACTIONS::about.GetFriendlyName(), wxS( "About KiCad Custom" ) );
    BOOST_TEST_INFO( "menu item: " << ACTIONS::about.GetMenuItem() );
    BOOST_CHECK( ACTIONS::about.GetMenuItem().StartsWith( wxS( "About KiCad Custom" ) ) );

    // other strings that mention KiCad (here: the upstream documentation) are left alone
    BOOST_CHECK_EQUAL( ACTIONS::gettingStarted.GetFriendlyName(), wxS( "Getting Started with KiCad" ) );
}


BOOST_AUTO_TEST_CASE( WindowTitles )
{
    BOOST_CHECK_EQUAL( BrandWindowTitle( wxS( "board \u2014 PCB Editor" ) ),
                       wxS( "board \u2014 PCB Editor \u2014 KiCad Custom" ) );
    BOOST_CHECK_EQUAL( BrandWindowTitle( wxEmptyString ), wxEmptyString );

    // The project manager's own titles already end with the product name (and maybe the version)
    const wxString version = GetMajorMinorVersion();

    BOOST_CHECK_EQUAL( BrandWindowTitle( wxS( "proj \u2014 KiCad Custom " ) + version ),
                       wxS( "proj \u2014 KiCad Custom " ) + version );
    BOOST_CHECK_EQUAL( BrandWindowTitle( wxS( "proj \u2014 KiCad Custom" ) ),
                       wxS( "proj \u2014 KiCad Custom" ) );
    BOOST_CHECK_EQUAL( BrandWindowTitle( wxS( "KiCad Custom " ) + version ), wxS( "KiCad Custom " ) + version );
    BOOST_CHECK_EQUAL( BrandWindowTitle( wxS( "KiCad Custom" ) ), wxS( "KiCad Custom" ) );

    // A board or project whose name merely contains the product name still gets the suffix
    BOOST_CHECK_EQUAL( BrandWindowTitle( wxS( "KiCad Custom demo \u2014 PCB Editor" ) ),
                       wxS( "KiCad Custom demo \u2014 PCB Editor \u2014 KiCad Custom" ) );
    BOOST_CHECK_EQUAL( BrandWindowTitle( wxS( "KiCad Custom demo" ) ),
                       wxS( "KiCad Custom demo \u2014 KiCad Custom" ) );
    BOOST_CHECK_EQUAL( BrandWindowTitle( wxS( "my KiCad Custom \u2014 Schematic Editor" ) ),
                       wxS( "my KiCad Custom \u2014 Schematic Editor \u2014 KiCad Custom" ) );
}


BOOST_AUTO_TEST_SUITE_END()
