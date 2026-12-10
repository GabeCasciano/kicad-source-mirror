/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.TXT for contributors.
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
 * along with this program; if not, you may find one here:
 * http://www.gnu.org/licenses/old-licenses/gpl-2.0.html
 * or you may search the http://www.gnu.org website for the version 2 license,
 * or you may write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA
 */

/**
 * @file test_project_file.cpp
 * Tests for PROJECT_FILE class.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>
#include <base_units.h>
#include <project.h>
#include <project/project_file.h>
#include <project/grid_angle_presets.h>
#include <project/impedance_settings.h>
#include <project/pdn_settings.h>
#include <project/project_local_settings.h>
#include <project/xsignals_settings.h>
#include <settings/settings_manager.h>
#include <wildcards_and_files_ext.h>
#include <wx/filename.h>

#include <json_common.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>

namespace fs = std::filesystem;


class PROJECT_FILE_TEST_FIXTURE
{
public:
    PROJECT_FILE_TEST_FIXTURE()
    {
        m_tempDir = fs::temp_directory_path() / "kicad_project_file_test";
        fs::remove_all( m_tempDir );
        fs::create_directories( m_tempDir );
    }

    ~PROJECT_FILE_TEST_FIXTURE()
    {
        fs::remove_all( m_tempDir );
    }

    fs::path m_tempDir;
};


BOOST_FIXTURE_TEST_SUITE( ProjectFile, PROJECT_FILE_TEST_FIXTURE )


/**
 * Test that SaveAs updates top-level sheet names when they match the old project name.
 *
 * Regression test for https://gitlab.com/kicad/code/kicad/-/issues/22853
 */
BOOST_AUTO_TEST_CASE( SaveAsUpdatesTopLevelSheetNames )
{
    fs::path oldProjectDir = m_tempDir / "old_project";
    fs::path newProjectDir = m_tempDir / "new_project";
    fs::create_directories( oldProjectDir );
    fs::create_directories( newProjectDir );

    wxString oldProjectPath = wxString( oldProjectDir.string() ) + wxFileName::GetPathSeparator()
                              + wxS( "old_project." ) + FILEEXT::ProjectFileExtension;

    PROJECT_FILE projectFile( oldProjectPath );

    // Add a top-level sheet with name matching the project name
    TOP_LEVEL_SHEET_INFO sheetInfo;
    sheetInfo.uuid = KIID();
    sheetInfo.name = wxS( "old_project" );
    sheetInfo.filename = wxS( "old_project.kicad_sch" );

    projectFile.GetTopLevelSheets().push_back( sheetInfo );

    // Add another sheet with a custom name that should NOT be changed
    TOP_LEVEL_SHEET_INFO customSheet;
    customSheet.uuid = KIID();
    customSheet.name = wxS( "CustomSheet" );
    customSheet.filename = wxS( "custom_sheet.kicad_sch" );

    projectFile.GetTopLevelSheets().push_back( customSheet );

    // Perform SaveAs to new project
    projectFile.SaveAs( wxString( newProjectDir.string() ), wxS( "new_project" ) );

    // Verify the sheet name was updated
    const std::vector<TOP_LEVEL_SHEET_INFO>& sheets = projectFile.GetTopLevelSheets();

    BOOST_REQUIRE_EQUAL( sheets.size(), 2 );

    // First sheet's name should be updated to match the new project name
    BOOST_CHECK_EQUAL( sheets[0].name, wxS( "new_project" ) );

    // First sheet's filename should also be updated
    BOOST_CHECK_EQUAL( sheets[0].filename, wxS( "new_project.kicad_sch" ) );

    // Second sheet's custom name should remain unchanged
    BOOST_CHECK_EQUAL( sheets[1].name, wxS( "CustomSheet" ) );

    // Second sheet's filename should remain unchanged
    BOOST_CHECK_EQUAL( sheets[1].filename, wxS( "custom_sheet.kicad_sch" ) );
}


/**
 * Test that LoadFromFile fixes stale top_level_sheets references after template copy.
 *
 * When a project is created from a template, files are renamed to match the new project name,
 * but the .kicad_pro content still references the template's filenames. LoadFromFile should
 * detect and correct these stale references.
 *
 * Regression test for https://gitlab.com/kicad/code/kicad/-/issues/22951
 */
BOOST_AUTO_TEST_CASE( LoadFixesStaleTopLevelSheetReferences )
{
    fs::path projectDir = m_tempDir / "my_project";
    fs::create_directories( projectDir );

    // Write a .kicad_pro that references "default.kicad_sch" (as if copied from a template)
    std::string proContent = R"({
        "meta": {
            "filename": "my_project.kicad_pro",
            "version": 3
        },
        "schematic": {
            "top_level_sheets": [
                {
                    "uuid": "00000000-0000-0000-0000-000000000000",
                    "name": "default",
                    "filename": "default.kicad_sch"
                }
            ]
        }
    })";

    fs::path proPath = projectDir / "my_project.kicad_pro";
    std::ofstream proFile( proPath );
    proFile << proContent;
    proFile.close();

    // Create the renamed schematic file (as if the template copy renamed it)
    fs::path schPath = projectDir / "my_project.kicad_sch";
    std::ofstream schFile( schPath );
    schFile << "(kicad_sch (version 20231120) (generator \"eeschema\") (generator_version \"9.99\")";
    schFile << " (uuid \"12345678-1234-1234-1234-123456789abc\")";
    schFile << " (paper \"A4\"))";
    schFile.close();

    // Load the project using SETTINGS_MANAGER
    SETTINGS_MANAGER settingsManager;
    settingsManager.LoadProject( wxString( proPath.string() ) );

    PROJECT& project = settingsManager.Prj();
    PROJECT_FILE& projectFile = project.GetProjectFile();

    const std::vector<TOP_LEVEL_SHEET_INFO>& sheets = projectFile.GetTopLevelSheets();

    BOOST_REQUIRE_EQUAL( sheets.size(), 1 );

    // The filename should have been corrected from "default.kicad_sch" to "my_project.kicad_sch"
    BOOST_CHECK_EQUAL( sheets[0].filename, wxS( "my_project.kicad_sch" ) );

    // The name should also be updated
    BOOST_CHECK_EQUAL( sheets[0].name, wxS( "my_project" ) );
}


/**
 * Test that LoadFromFile does NOT modify top_level_sheets when references are already valid.
 */
BOOST_AUTO_TEST_CASE( LoadPreservesValidTopLevelSheetReferences )
{
    fs::path projectDir = m_tempDir / "valid_project";
    fs::create_directories( projectDir );

    // Write a .kicad_pro with valid references
    std::string proContent = R"({
        "meta": {
            "filename": "valid_project.kicad_pro",
            "version": 3
        },
        "schematic": {
            "top_level_sheets": [
                {
                    "uuid": "00000000-0000-0000-0000-000000000000",
                    "name": "valid_project",
                    "filename": "valid_project.kicad_sch"
                }
            ]
        }
    })";

    fs::path proPath = projectDir / "valid_project.kicad_pro";
    std::ofstream proFile( proPath );
    proFile << proContent;
    proFile.close();

    // Create the schematic file that matches the reference
    fs::path schPath = projectDir / "valid_project.kicad_sch";
    std::ofstream schFile( schPath );
    schFile << "(kicad_sch (version 20231120) (generator \"eeschema\") (generator_version \"9.99\")";
    schFile << " (uuid \"12345678-1234-1234-1234-123456789abc\")";
    schFile << " (paper \"A4\"))";
    schFile.close();

    SETTINGS_MANAGER settingsManager;
    settingsManager.LoadProject( wxString( proPath.string() ) );

    PROJECT& project = settingsManager.Prj();
    PROJECT_FILE& projectFile = project.GetProjectFile();

    const std::vector<TOP_LEVEL_SHEET_INFO>& sheets = projectFile.GetTopLevelSheets();

    BOOST_REQUIRE_EQUAL( sheets.size(), 1 );

    // References should be unchanged
    BOOST_CHECK_EQUAL( sheets[0].filename, wxS( "valid_project.kicad_sch" ) );
    BOOST_CHECK_EQUAL( sheets[0].name, wxS( "valid_project" ) );
}


/**
 * Test that loading a project by an absolute path is idempotent and does not evict (and free) the
 * already-loaded project when the same project is loaded again by its absolute path.
 *
 * This guards the invariant relied upon by `kicad-cli jobset run`. The jobset runner loads the
 * project once and holds the resulting PROJECT* across many kiface job calls. Each kiface board
 * loader looks the project up by its absolute path and loads it if not already present. If the
 * jobset runner had loaded the project by a relative path, the two paths would key different map
 * entries, the second (active) load would evict and free the first, and the held PROJECT* would
 * dangle, crashing in JOBS_OUTPUT_ARCHIVE::HandleOutputs.
 *
 * Regression test for https://gitlab.com/kicad/code/kicad/-/issues/24474
 */
BOOST_AUTO_TEST_CASE( LoadProjectByAbsolutePathIsStable )
{
    fs::path projectDir = m_tempDir / "jobset_project";
    fs::create_directories( projectDir );

    std::string proContent = R"({
        "meta": {
            "filename": "jobset_project.kicad_pro",
            "version": 3
        }
    })";

    fs::path proPath = projectDir / "jobset_project.kicad_pro";
    std::ofstream proFile( proPath );
    proFile << proContent;
    proFile.close();

    wxFileName absFn( wxString( proPath.string() ) );
    absFn.MakeAbsolute();
    wxString absPath = absFn.GetFullPath();

    SETTINGS_MANAGER settingsManager;

    // Load as the fixed jobset runner does: by absolute path.
    BOOST_REQUIRE( settingsManager.LoadProject( absPath ) );

    PROJECT* heldProject = settingsManager.GetProject( absPath );
    BOOST_REQUIRE( heldProject != nullptr );

    // Simulate the kiface board loader resolving and (re)loading the project by its absolute path.
    BOOST_REQUIRE( settingsManager.LoadProject( absPath, true ) );

    // The second load must be a no-op for the held pointer; the project must not have been evicted.
    PROJECT* afterReload = settingsManager.GetProject( absPath );
    BOOST_CHECK( afterReload == heldProject );

    // The held pointer must still resolve to the same project name (i.e. it was not freed).
    BOOST_CHECK_EQUAL( heldProject->GetProjectFullName(), absPath );
}


/**
 * Unloading a non-active project must save it to its own directory, not the active one's.
 *
 * SETTINGS_MANAGER once resolved the save path through Prj() (the active project) rather
 * than the owning project, so unloading a same-named resident project clobbered the active
 * project's .kicad_pro with the unloaded project's data.
 *
 * Regression test for https://gitlab.com/kicad/code/kicad/-/issues/24607
 */
BOOST_AUTO_TEST_CASE( UnloadProjectSavesToOwnDirectory )
{
    fs::path projADir = m_tempDir / "proj_a";
    fs::path projBDir = m_tempDir / "proj_b";
    fs::create_directories( projADir );
    fs::create_directories( projBDir );

    // Shared basename in different directories reproduces the cross-project clobber.  The
    // matching schematic keeps LoadFromFile from flagging the project as migrated, which
    // would otherwise suppress the auto-save under test.
    const std::string projectName = "shared_name";

    auto writeProject = [&]( const fs::path& aDir )
    {
        std::string content = "{\n"
                              "    \"meta\": {\n"
                              "        \"filename\": \"" + projectName + ".kicad_pro\",\n"
                              "        \"version\": 3\n"
                              "    },\n"
                              "    \"schematic\": {\n"
                              "        \"top_level_sheets\": [\n"
                              "            {\n"
                              "                \"uuid\": \"00000000-0000-0000-0000-000000000000\",\n"
                              "                \"name\": \"" + projectName + "\",\n"
                              "                \"filename\": \"" + projectName + ".kicad_sch\"\n"
                              "            }\n"
                              "        ]\n"
                              "    }\n"
                              "}\n";
        std::ofstream out( aDir / ( projectName + ".kicad_pro" ) );
        out << content;
        out.close();

        std::ofstream sch( aDir / ( projectName + ".kicad_sch" ) );
        sch << "(kicad_sch (version 20231120) (generator \"eeschema\") (generator_version \"9.99\")";
        sch << " (uuid \"12345678-1234-1234-1234-123456789abc\") (paper \"A4\"))";
        sch.close();
    };

    fs::path proAPath = projADir / ( projectName + ".kicad_pro" );
    fs::path proBPath = projBDir / ( projectName + ".kicad_pro" );
    writeProject( projADir );
    writeProject( projBDir );

    SETTINGS_MANAGER mgr;

    // A becomes the active project; B is loaded but left non-active so both are resident.
    BOOST_REQUIRE( mgr.LoadProject( wxString( proAPath.string() ), true ) );
    BOOST_REQUIRE( mgr.LoadProject( wxString( proBPath.string() ), false ) );

    PROJECT* projB = mgr.GetProject( wxString( proBPath.string() ) );
    BOOST_REQUIRE( projB != nullptr );

    // Prj() must be A so that a Prj()-based path resolution would target the wrong directory.
    BOOST_REQUIRE_EQUAL( mgr.Prj().GetProjectFullName(), wxString( proAPath.string() ) );

    // Mark B's project file so the save has something distinctive to persist.
    projB->GetProjectFile().m_TextVars[wxS( "OWNER" )] = wxS( "proj_b" );

    BOOST_REQUIRE( mgr.UnloadProject( projB, true ) );

    auto readFile = []( const fs::path& aPath )
    {
        std::ifstream in( aPath );
        std::stringstream buffer;
        buffer << in.rdbuf();
        return buffer.str();
    };

    // B's own file must have received B's marker.
    std::string savedB = readFile( proBPath );
    BOOST_CHECK_MESSAGE( savedB.find( "OWNER" ) != std::string::npos,
                         "unloaded project must be saved to its own directory" );

    // A's identically named file must not have been clobbered with B's data.
    std::string savedA = readFile( proAPath );
    BOOST_CHECK_MESSAGE( savedA.find( "OWNER" ) == std::string::npos,
                         "active project's file must not receive the unloaded project's data" );
}


/**
 * Opening a project and saving it without any user change must not rewrite the .kicad_pro.
 *
 * A file written by an older build omits parameters added since, so on load those parameters
 * hold their defaults while being absent from the file. Store() once counted every such absent
 * parameter as modified, which resurrected the missing keys and rewrote an otherwise-unchanged
 * project (and its .kicad_prl), spuriously touching version control and file timestamps.
 *
 * Regression test for https://gitlab.com/kicad/code/kicad/-/issues/24402
 */
BOOST_AUTO_TEST_CASE( NoRewriteWhenUnchanged )
{
    fs::path projectDir = m_tempDir / "unchanged_project";
    fs::create_directories( projectDir );

    fs::path proPath = projectDir / "unchanged_project.kicad_pro";

    // Produce a canonical, fully-populated current-version file with KiCad's own writer so the
    // reload round-trip is otherwise clean.
    {
        std::ofstream seed( proPath );
        seed << R"({"meta":{"version":3}})";
        seed.close();

        SETTINGS_MANAGER mgr;
        BOOST_REQUIRE( mgr.LoadProject( wxString( proPath.string() ), true ) );
        BOOST_REQUIRE( mgr.SaveProject() );
        mgr.UnloadProject( &mgr.Prj(), false );
    }

    auto readFile = []( const fs::path& aPath )
    {
        std::ifstream in( aPath );
        std::stringstream buffer;
        buffer << in.rdbuf();
        return buffer.str();
    };

    // Drop keys the file would omit if saved before those parameters existed. The scalar
    // board.ipc2581 block covers the plain PARAM path; schematic.bus_aliases (default null in
    // memory but serialized as {}) covers the PARAM_LAMBDA path. Both hold their defaults, so a
    // no-op load must not resurrect them.
    {
        nlohmann::json js = nlohmann::json::parse( readFile( proPath ) );
        js["board"].erase( "ipc2581" );
        js["schematic"].erase( "bus_aliases" );

        std::ofstream out( proPath );
        out << std::setw( 2 ) << js << std::endl;
        out.close();
    }

    std::string before = readFile( proPath );
    BOOST_REQUIRE( before.find( "ipc2581" ) == std::string::npos );
    BOOST_REQUIRE( before.find( "bus_aliases" ) == std::string::npos );

    SETTINGS_MANAGER mgr;
    BOOST_REQUIRE( mgr.LoadProject( wxString( proPath.string() ), true ) );

    PROJECT_FILE& projectFile = mgr.Prj().GetProjectFile();

    // The auto-save path must decline to write when nothing changed.
    BOOST_CHECK( !projectFile.SaveToFile( wxString( projectDir.string() ) ) );

    // And the on-disk file must be byte-for-byte unchanged.
    BOOST_CHECK_EQUAL( before, readFile( proPath ) );
}


/**
 * Rotated grid: the per-board grid angle is read from, and saved to, its own top-level key in
 * the .kicad_pro, and defaults to zero when the key is absent.
 */
BOOST_AUTO_TEST_CASE( RotatedGridAngleRoundTrip )
{
    fs::path projectDir = m_tempDir / "rot_grid";
    fs::create_directories( projectDir );
    fs::path proPath = projectDir / "rot_grid.kicad_pro";

    {
        std::ofstream proFile( proPath );
        proFile << R"({ "meta": { "filename": "rot_grid.kicad_pro", "version": 3 },
                        "rotated_grid": { "angle_deg": 21.0 } })";
    }

    {
        SETTINGS_MANAGER settingsManager;
        settingsManager.LoadProject( wxString( proPath.string() ) );
        PROJECT_FILE& projectFile = settingsManager.Prj().GetProjectFile();

        BOOST_CHECK_CLOSE( projectFile.m_GridRotationDeg, 21.0, 1e-9 );

        projectFile.m_GridRotationDeg = 69.0;
        settingsManager.SaveProject();
    }

    {
        std::ifstream in( proPath );
        nlohmann::json saved = nlohmann::json::parse( in );
        BOOST_CHECK_CLOSE( saved["rotated_grid"]["angle_deg"].get<double>(), 69.0, 1e-9 );
    }

    {
        SETTINGS_MANAGER settingsManager;
        settingsManager.LoadProject( wxString( proPath.string() ) );
        BOOST_CHECK_CLOSE( settingsManager.Prj().GetProjectFile().m_GridRotationDeg, 69.0, 1e-9 );
    }
}


BOOST_AUTO_TEST_CASE( RotatedGridAngleDefaultsToZero )
{
    fs::path projectDir = m_tempDir / "plain";
    fs::create_directories( projectDir );
    fs::path proPath = projectDir / "plain.kicad_pro";

    {
        std::ofstream proFile( proPath );
        proFile << R"({ "meta": { "filename": "plain.kicad_pro", "version": 3 } })";
    }

    SETTINGS_MANAGER settingsManager;
    settingsManager.LoadProject( wxString( proPath.string() ) );
    BOOST_CHECK_EQUAL( settingsManager.Prj().GetProjectFile().m_GridRotationDeg, 0.0 );
}


/**
 * Rotated grid: a project whose grid was never rotated is saved the way stock KiCad 10 saves it,
 * with no "rotated_grid" key.  Once the key is in the file it is kept and updated, so a return to
 * 0° is saved too.
 */
BOOST_AUTO_TEST_CASE( RotatedGridAngleZeroAddsNoKey )
{
    fs::path projectDir = m_tempDir / "unrotated";
    fs::create_directories( projectDir );
    fs::path plainPath = projectDir / "unrotated.kicad_pro";
    fs::path rotatedPath = projectDir / "was_rotated.kicad_pro";

    {
        std::ofstream proFile( plainPath );
        proFile << R"({ "meta": { "filename": "unrotated.kicad_pro", "version": 3 } })";
    }
    {
        std::ofstream proFile( rotatedPath );
        proFile << R"({ "meta": { "filename": "was_rotated.kicad_pro", "version": 3 },
                        "rotated_grid": { "angle_deg": 21.0 } })";
    }

    {
        SETTINGS_MANAGER settingsManager;
        BOOST_REQUIRE( settingsManager.LoadProject( wxString( plainPath.string() ) ) );
        BOOST_REQUIRE( settingsManager.SaveProject() );    // a minimal file is always rewritten
    }

    {
        std::ifstream in( plainPath );
        nlohmann::json saved = nlohmann::json::parse( in );
        BOOST_CHECK( saved.contains( "meta" ) );
        BOOST_CHECK( !saved.contains( "rotated_grid" ) );
    }

    {
        SETTINGS_MANAGER settingsManager;
        BOOST_REQUIRE( settingsManager.LoadProject( wxString( rotatedPath.string() ) ) );
        settingsManager.Prj().GetProjectFile().m_GridRotationDeg = 0.0;
        BOOST_REQUIRE( settingsManager.SaveProject() );
    }

    {
        std::ifstream in( rotatedPath );
        nlohmann::json saved = nlohmann::json::parse( in );
        BOOST_REQUIRE( saved.contains( "rotated_grid" ) );
        BOOST_CHECK_EQUAL( saved["rotated_grid"]["angle_deg"].get<double>(), 0.0 );
    }
}


/**
 * Grid Angle panel: saved grid angles live in "rotated_grid.presets", origins in mm; they load
 * into board units, normalised, and are saved back whole, next to the current angle.
 */
BOOST_AUTO_TEST_CASE( GridAnglePresetsRoundTrip )
{
    fs::path projectDir = m_tempDir / "grid_presets";
    fs::create_directories( projectDir );
    fs::path proPath = projectDir / "grid_presets.kicad_pro";

    {
        std::ofstream proFile( proPath );
        proFile << R"({ "meta": { "filename": "grid_presets.kicad_pro", "version": 3 },
                        "rotated_grid": { "angle_deg": 21.0, "presets": [
                            { "name": "Left arm", "angle_deg": 21.0, "origin_mm": [ 102.5, 48.0 ] },
                            { "name": "Wrap", "angle_deg": 200.0, "origin_mm": [ 0, 0 ] } ] } })";
    }

    {
        SETTINGS_MANAGER settingsManager;
        BOOST_REQUIRE( settingsManager.LoadProject( wxString( proPath.string() ) ) );
        std::vector<GRID_ANGLE_PRESET>& presets =
                settingsManager.Prj().GetProjectFile().m_GridAnglePresets;

        BOOST_REQUIRE_EQUAL( presets.size(), 2 );
        BOOST_CHECK_EQUAL( presets[0].m_Name, wxS( "Left arm" ) );
        BOOST_CHECK_CLOSE( presets[0].m_AngleDeg, 21.0, 1e-9 );
        BOOST_CHECK_EQUAL( presets[0].m_Origin,
                           VECTOR2I( pcbIUScale.mmToIU( 102.5 ), pcbIUScale.mmToIU( 48.0 ) ) );
        BOOST_CHECK_CLOSE( presets[1].m_AngleDeg, -160.0, 1e-9 );

        presets.push_back( { wxS( "Right arm" ), -21.0,
                             VECTOR2I( pcbIUScale.mmToIU( 157.5 ), pcbIUScale.mmToIU( 48.0 ) ) } );
        BOOST_REQUIRE( settingsManager.SaveProject() );
    }

    {
        std::ifstream in( proPath );
        nlohmann::json saved = nlohmann::json::parse( in );
        BOOST_REQUIRE( saved["rotated_grid"]["presets"].is_array() );
        BOOST_CHECK_EQUAL( saved["rotated_grid"]["presets"].size(), 3 );
        BOOST_CHECK_CLOSE( saved["rotated_grid"]["angle_deg"].get<double>(), 21.0, 1e-9 );
        BOOST_CHECK_CLOSE( saved["rotated_grid"]["presets"][2]["origin_mm"][0].get<double>(),
                           157.5, 1e-9 );
    }

    {
        SETTINGS_MANAGER settingsManager;
        BOOST_REQUIRE( settingsManager.LoadProject( wxString( proPath.string() ) ) );
        BOOST_CHECK_EQUAL( settingsManager.Prj().GetProjectFile().m_GridAnglePresets.size(), 3 );
    }
}


/**
 * Grid Angle panel: a project that never saved a grid angle is written as stock KiCad 10 writes
 * it, with no "rotated_grid" key at all.
 */
BOOST_AUTO_TEST_CASE( GridAnglePresetsAbsentAddsNoKey )
{
    fs::path projectDir = m_tempDir / "no_presets";
    fs::create_directories( projectDir );
    fs::path proPath = projectDir / "no_presets.kicad_pro";

    {
        std::ofstream proFile( proPath );
        proFile << R"({ "meta": { "filename": "no_presets.kicad_pro", "version": 3 } })";
    }

    {
        SETTINGS_MANAGER settingsManager;
        BOOST_REQUIRE( settingsManager.LoadProject( wxString( proPath.string() ) ) );
        BOOST_CHECK( settingsManager.Prj().GetProjectFile().m_GridAnglePresets.empty() );
        BOOST_REQUIRE( settingsManager.SaveProject() );
    }

    std::ifstream in( proPath );
    nlohmann::json saved = nlohmann::json::parse( in );
    BOOST_CHECK( saved.contains( "meta" ) );
    BOOST_CHECK( !saved.contains( "rotated_grid" ) );
}


/**
 * Grid Angle panel: the list is saved whole, so a deleted entry stays deleted, and deleting the
 * last one leaves an empty list.
 */
BOOST_AUTO_TEST_CASE( GridAnglePresetsDeletedStayDeleted )
{
    fs::path projectDir = m_tempDir / "deleted_presets";
    fs::create_directories( projectDir );
    fs::path proPath = projectDir / "deleted_presets.kicad_pro";

    {
        std::ofstream proFile( proPath );
        proFile << R"({ "meta": { "filename": "deleted_presets.kicad_pro", "version": 3 },
                        "rotated_grid": { "presets": [
                            { "name": "First", "angle_deg": 21.0, "origin_mm": [ 1, 2 ] },
                            { "name": "Second", "angle_deg": -21.0, "origin_mm": [ 3, 4 ] } ] } })";
    }

    {
        SETTINGS_MANAGER settingsManager;
        BOOST_REQUIRE( settingsManager.LoadProject( wxString( proPath.string() ) ) );
        std::vector<GRID_ANGLE_PRESET>& presets =
                settingsManager.Prj().GetProjectFile().m_GridAnglePresets;
        BOOST_REQUIRE_EQUAL( presets.size(), 2 );
        presets.erase( presets.begin() );
        BOOST_REQUIRE( settingsManager.SaveProject() );
    }

    {
        SETTINGS_MANAGER settingsManager;
        BOOST_REQUIRE( settingsManager.LoadProject( wxString( proPath.string() ) ) );
        std::vector<GRID_ANGLE_PRESET>& presets =
                settingsManager.Prj().GetProjectFile().m_GridAnglePresets;
        BOOST_REQUIRE_EQUAL( presets.size(), 1 );
        BOOST_CHECK_EQUAL( presets[0].m_Name, wxS( "Second" ) );
        presets.clear();
        BOOST_REQUIRE( settingsManager.SaveProject() );
    }

    std::ifstream in( proPath );
    nlohmann::json saved = nlohmann::json::parse( in );
    BOOST_REQUIRE( saved["rotated_grid"].contains( "presets" ) );
    BOOST_CHECK_EQUAL( saved["rotated_grid"]["presets"], nlohmann::json::array() );
}


/**
 * Grid Angle panel: a hand-edited file loads the good entries and skips the rest; an entry
 * without a usable name is named after its angle.
 */
BOOST_AUTO_TEST_CASE( GridAnglePresetsMalformedEntrySkipped )
{
    fs::path projectDir = m_tempDir / "junk_presets";
    fs::create_directories( projectDir );
    fs::path proPath = projectDir / "junk_presets.kicad_pro";

    {
        std::ofstream proFile( proPath );
        proFile << R"({ "meta": { "filename": "junk_presets.kicad_pro", "version": 3 },
                        "rotated_grid": { "presets": [
                            5,
                            { "name": "ok", "angle_deg": 21, "origin_mm": [ 1, 2 ] },
                            { "angle_deg": "x", "origin_mm": [ 1, 2 ] },
                            { "angle_deg": 21, "origin_mm": [ 1 ] },
                            { "angle_deg": 1e9, "origin_mm": [ 1, 2 ] },
                            { "angle_deg": -21, "origin_mm": [ 3, 4 ] } ] } })";
    }

    SETTINGS_MANAGER settingsManager;
    BOOST_REQUIRE( settingsManager.LoadProject( wxString( proPath.string() ) ) );
    const std::vector<GRID_ANGLE_PRESET>& presets =
            settingsManager.Prj().GetProjectFile().m_GridAnglePresets;

    BOOST_REQUIRE_EQUAL( presets.size(), 2 );
    BOOST_CHECK_EQUAL( presets[0].m_Name, wxS( "ok" ) );
    BOOST_CHECK_EQUAL( presets[1].m_Name, wxString::FromUTF8( "-21°" ) );
    BOOST_CHECK_EQUAL( presets[1].m_Origin,
                       VECTOR2I( pcbIUScale.mmToIU( 3.0 ), pcbIUScale.mmToIU( 4.0 ) ) );
}


/**
 * xSignals (kicad-custom feature 4): the per-project setting lives under its own top-level key
 * "kicad_custom_xsignals". Off by default; an untouched project is never rewritten.
 */
BOOST_AUTO_TEST_CASE( XSignalsDefaultsToOff )
{
    fs::path projectDir = m_tempDir / "xsig_default";
    fs::create_directories( projectDir );
    fs::path proPath = projectDir / "xsig_default.kicad_pro";

    {
        std::ofstream seed( proPath );
        seed << R"({"meta":{"version":3}})";
        seed.close();

        SETTINGS_MANAGER mgr;
        BOOST_REQUIRE( mgr.LoadProject( wxString( proPath.string() ), true ) );
        BOOST_REQUIRE( mgr.SaveProject() );
        mgr.UnloadProject( &mgr.Prj(), false );
    }

    auto readFile = []( const fs::path& aPath )
    {
        std::ifstream     in( aPath );
        std::stringstream buffer;
        buffer << in.rdbuf();
        return buffer.str();
    };

    // A project written before the setting existed has no key at all.
    {
        nlohmann::json js = nlohmann::json::parse( readFile( proPath ) );
        js.erase( "kicad_custom_xsignals" );
        js["board"].erase( "ipc2581" );
        js["schematic"].erase( "bus_aliases" );

        std::ofstream out( proPath );
        out << std::setw( 2 ) << js << std::endl;
        out.close();
    }

    std::string before = readFile( proPath );
    BOOST_REQUIRE( before.find( "kicad_custom_xsignals" ) == std::string::npos );

    SETTINGS_MANAGER mgr;
    BOOST_REQUIRE( mgr.LoadProject( wxString( proPath.string() ), true ) );

    PROJECT_FILE& projectFile = mgr.Prj().GetProjectFile();

    BOOST_CHECK( projectFile.m_XSignals.m_Mode == XSIGNALS_MODE::OFF );
    BOOST_CHECK( projectFile.m_XSignals.m_ChainNames.empty() );
    BOOST_CHECK( projectFile.m_XSignals.m_Terminals.empty() );
    BOOST_CHECK( !projectFile.m_XSignals.IsReadOnly() );

    BOOST_CHECK( !projectFile.SaveToFile( wxString( projectDir.string() ) ) );
    BOOST_CHECK_EQUAL( before, readFile( proPath ) );
}


/**
 * Impedance profiles (kicad-custom): the panel's extra data lives under its own top-level key,
 * "kicad_custom_impedance", which is written only when it holds something (or was in the file).
 */
namespace
{

const char* IMPEDANCE_JSON = R"({ "meta": { "filename": "imp.kicad_pro", "version": 3 },
  "kicad_custom_impedance": { "version": 1,
    "fabrication": { "etch_mm": 0.0127, "mask_over_trace_mm": 0.01524, "mask_between_traces_mm": 0.0254 },
    "profiles": [ { "name": "SE50", "auto": true, "tolerance_pct": 10.0,
                    "stackup_fingerprint": "fnv1a64:0123456789abcdef",
                    "rows": [ { "layer": "F.Cu", "width_locked": false, "gap_locked": false,
                                "last_computed": { "width": 150876, "gap": 0 } } ] } ] } })";


nlohmann::json readJson( const fs::path& aPath )
{
    std::ifstream in( aPath );
    return nlohmann::json::parse( in );
}


fs::path writeProject( const fs::path& aDir, const std::string& aName, const std::string& aContents )
{
    fs::create_directories( aDir );
    fs::path proPath = aDir / ( aName + ".kicad_pro" );
    std::ofstream out( proPath );
    out << aContents;
    return proPath;
}

} // namespace


BOOST_AUTO_TEST_CASE( ImpedanceDataRoundTrip )
{
    fs::path proPath = writeProject( m_tempDir / "imp", "imp", IMPEDANCE_JSON );

    {
        SETTINGS_MANAGER mgr;
        BOOST_REQUIRE( mgr.LoadProject( wxString( proPath.string() ) ) );
        IMPEDANCE_PROJECT_DATA& data = mgr.Prj().GetProjectFile().m_ImpedanceData;

        BOOST_REQUIRE_EQUAL( data.Profiles.size(), 1u );
        BOOST_CHECK_EQUAL( data.Profiles[0].Name, wxS( "SE50" ) );
        BOOST_CHECK( data.Profiles[0].Auto );
        BOOST_CHECK_EQUAL( data.Profiles[0].StackupFingerprint, wxS( "fnv1a64:0123456789abcdef" ) );
        BOOST_REQUIRE_EQUAL( data.Profiles[0].Rows.size(), 1u );
        BOOST_CHECK_EQUAL( data.Profiles[0].Rows[0].Layer, wxS( "F.Cu" ) );
        BOOST_REQUIRE( data.Profiles[0].Rows[0].LastWidth.has_value() );
        BOOST_CHECK_EQUAL( *data.Profiles[0].Rows[0].LastWidth, 150876 );
        BOOST_CHECK_EQUAL( data.Fab.EtchReduction, 12700 );
        BOOST_CHECK_EQUAL( data.Fab.MaskOverTrace, 15240 );
        BOOST_CHECK_EQUAL( data.Fab.MaskBetweenTraces, 25400 );

        data.Profiles[0].TolerancePct = 5.0;
        BOOST_REQUIRE( mgr.SaveProject() );
    }

    nlohmann::json saved = readJson( proPath );
    BOOST_CHECK_EQUAL( saved["kicad_custom_impedance"]["version"].get<int>(), 1 );
    BOOST_CHECK_CLOSE( saved["kicad_custom_impedance"]["profiles"][0]["tolerance_pct"].get<double>(), 5.0,
                       1e-9 );
    BOOST_CHECK_EQUAL(
            saved["kicad_custom_impedance"]["profiles"][0]["rows"][0]["last_computed"]["width"].get<int>(),
            150876 );

    SETTINGS_MANAGER mgr;
    BOOST_REQUIRE( mgr.LoadProject( wxString( proPath.string() ) ) );
    BOOST_CHECK_CLOSE( mgr.Prj().GetProjectFile().m_ImpedanceData.Profiles[0].TolerancePct, 5.0, 1e-9 );
}


BOOST_AUTO_TEST_CASE( ImpedanceDataAbsentWhenUnused )
{
    fs::path proPath = writeProject( m_tempDir / "plain_imp", "plain_imp",
                                     R"({ "meta": { "filename": "plain_imp.kicad_pro", "version": 3 } })" );

    {
        SETTINGS_MANAGER mgr;
        BOOST_REQUIRE( mgr.LoadProject( wxString( proPath.string() ) ) );
        BOOST_CHECK( mgr.Prj().GetProjectFile().m_ImpedanceData.IsEmpty() );
        BOOST_REQUIRE( mgr.SaveProject() );
    }

    BOOST_CHECK( !readJson( proPath ).contains( "kicad_custom_impedance" ) );
}


BOOST_AUTO_TEST_CASE( ImpedanceDataDeletedProfileStaysDeleted )
{
    nlohmann::json js = nlohmann::json::parse( IMPEDANCE_JSON );
    nlohmann::json second = js["kicad_custom_impedance"]["profiles"][0];
    second["name"] = "B";
    js["kicad_custom_impedance"]["profiles"][0]["name"] = "A";
    js["kicad_custom_impedance"]["profiles"].push_back( second );

    fs::path proPath = writeProject( m_tempDir / "imp_del", "imp_del", js.dump() );

    {
        SETTINGS_MANAGER mgr;
        BOOST_REQUIRE( mgr.LoadProject( wxString( proPath.string() ) ) );
        IMPEDANCE_PROJECT_DATA& data = mgr.Prj().GetProjectFile().m_ImpedanceData;
        BOOST_REQUIRE_EQUAL( data.Profiles.size(), 2u );

        data.PruneProfiles( { wxS( "A" ) } );
        BOOST_REQUIRE( mgr.SaveProject() );
    }

    SETTINGS_MANAGER mgr;
    BOOST_REQUIRE( mgr.LoadProject( wxString( proPath.string() ) ) );
    const IMPEDANCE_PROJECT_DATA& data = mgr.Prj().GetProjectFile().m_ImpedanceData;
    BOOST_REQUIRE_EQUAL( data.Profiles.size(), 1u );
    BOOST_CHECK_EQUAL( data.Profiles[0].Name, wxS( "A" ) );
    BOOST_CHECK( data.Find( wxS( "B" ) ) == nullptr );
}


BOOST_AUTO_TEST_CASE( ImpedanceDataEmptiedKeepsSection )
{
    fs::path proPath = writeProject( m_tempDir / "imp_empty", "imp_empty", IMPEDANCE_JSON );

    {
        SETTINGS_MANAGER mgr;
        BOOST_REQUIRE( mgr.LoadProject( wxString( proPath.string() ) ) );
        IMPEDANCE_PROJECT_DATA& data = mgr.Prj().GetProjectFile().m_ImpedanceData;
        data.Profiles.clear();
        data.Fab = IMPEDANCE_FAB_ALLOWANCES();
        BOOST_CHECK( data.IsEmpty() );
        BOOST_REQUIRE( mgr.SaveProject() );
    }

    nlohmann::json saved = readJson( proPath );
    BOOST_REQUIRE( saved.contains( "kicad_custom_impedance" ) );
    BOOST_CHECK( saved["kicad_custom_impedance"]["profiles"].is_array() );
    BOOST_CHECK( saved["kicad_custom_impedance"]["profiles"].empty() );

    SETTINGS_MANAGER mgr;
    BOOST_REQUIRE( mgr.LoadProject( wxString( proPath.string() ) ) );
    BOOST_CHECK( mgr.Prj().GetProjectFile().m_ImpedanceData.Profiles.empty() );
}


BOOST_AUTO_TEST_CASE( ImpedanceDataClampsGarbage )
{
    nlohmann::json js = nlohmann::json::parse( IMPEDANCE_JSON );
    js["kicad_custom_impedance"]["profiles"][0]["tolerance_pct"] = -3;
    js["kicad_custom_impedance"]["fabrication"]["etch_mm"] = "x";
    js["kicad_custom_impedance"]["profiles"][0]["rows"][0]["layer"] = "Foo";

    IMPEDANCE_PROJECT_DATA data = IMPEDANCE_PROJECT_DATA::FromJson( js["kicad_custom_impedance"] );

    BOOST_REQUIRE_EQUAL( data.Profiles.size(), 1u );
    BOOST_CHECK_CLOSE( data.Profiles[0].TolerancePct, 0.1, 1e-9 );
    BOOST_CHECK_EQUAL( data.Fab.EtchReduction, 12700 );
    BOOST_CHECK( data.Profiles[0].Rows.empty() );

    // Not an object at all: defaults, and nothing to write back
    IMPEDANCE_PROJECT_DATA none = IMPEDANCE_PROJECT_DATA::FromJson( nlohmann::json( 42 ) );
    BOOST_CHECK( none.IsEmpty() );
    BOOST_CHECK( none.ToJson().is_null() );
}


BOOST_AUTO_TEST_CASE( MergeProfileRenamesCollapsesChains )
{
    std::map<wxString, wxString> all;
    MergeProfileRenames( all, { { wxS( "a" ), wxS( "b" ) } } );
    MergeProfileRenames( all, { { wxS( "b" ), wxS( "c" ) } } );

    BOOST_REQUIRE_EQUAL( all.size(), 1u );
    BOOST_CHECK_EQUAL( all[wxS( "a" )], wxS( "c" ) );

    std::map<wxString, wxString> back;
    MergeProfileRenames( back, { { wxS( "x" ), wxS( "y" ) } } );
    MergeProfileRenames( back, { { wxS( "y" ), wxS( "x" ) } } );
    BOOST_CHECK( back.empty() );
}


/**
 * xSignals: the net inspector's "group by net chain" choice is written to the .kicad_prl only
 * while the project has xSignals on.  With it off the file is what stock KiCad 10 writes, and a
 * key already there is kept, as stock keeps keys it doesn't know.
 */
BOOST_AUTO_TEST_CASE( XSignalsOffWritesNoInspectorChainKey )
{
    fs::path projectDir = m_tempDir / "xsig_prl";
    fs::create_directories( projectDir );
    fs::path proPath = projectDir / "xsig_prl.kicad_pro";
    fs::path prlPath = projectDir / "xsig_prl.kicad_prl";

    {
        std::ofstream seed( proPath );
        seed << R"({"meta":{"version":3}})";
    }

    auto readPanel = [&]() -> nlohmann::json
    {
        std::ifstream  in( prlPath );
        nlohmann::json prl = nlohmann::json::parse( in );
        BOOST_REQUIRE( prl.contains( "net_inspector_panel" ) );
        return prl["net_inspector_panel"];
    };

    auto saveWith = [&]( XSIGNALS_MODE aMode, const wxString& aFilter, std::optional<bool> aGroupByChain )
    {
        SETTINGS_MANAGER mgr;
        BOOST_REQUIRE( mgr.LoadProject( wxString( proPath.string() ), true ) );
        mgr.Prj().GetProjectFile().m_XSignals.m_Mode = aMode;

        PANEL_NET_INSPECTOR_SETTINGS& panel = mgr.Prj().GetLocalSettings().m_NetInspectorPanel;
        panel.filter_text = aFilter;

        if( aGroupByChain )
            panel.group_by_net_chain = *aGroupByChain;

        BOOST_REQUIRE( mgr.SaveProject() );
        mgr.UnloadProject( &mgr.Prj(), false );
    };

    // Off (every existing project): no key.
    saveWith( XSIGNALS_MODE::OFF, wxS( "DQ" ), std::nullopt );
    BOOST_CHECK_EQUAL( readPanel()["filter_text"].get<std::string>(), "DQ" );
    BOOST_CHECK( !readPanel().contains( "group_by_net_chain" ) );

    // On: written.
    saveWith( XSIGNALS_MODE::AUTO, wxS( "DQ" ), true );
    BOOST_REQUIRE( readPanel().contains( "group_by_net_chain" ) );
    BOOST_CHECK( readPanel()["group_by_net_chain"].get<bool>() );

    // Off again: the key from the earlier save stays as it was.
    saveWith( XSIGNALS_MODE::OFF, wxS( "DM" ), std::nullopt );
    BOOST_CHECK_EQUAL( readPanel()["filter_text"].get<std::string>(), "DM" );
    BOOST_REQUIRE( readPanel().contains( "group_by_net_chain" ) );
    BOOST_CHECK( readPanel()["group_by_net_chain"].get<bool>() );
}


/**
 * xSignals: a .kicad_pro rewritten for any other reason gets no "kicad_custom_xsignals" key while
 * xSignals is off and unused, so the file is the one stock KiCad 10 writes.  Once the key is in
 * the file it is replaced on every save (not merged), so a removed name and Off are recorded.
 */
BOOST_AUTO_TEST_CASE( XSignalsOffAddsNoKeyWhenProjectIsRewritten )
{
    fs::path projectDir = m_tempDir / "xsig_rewrite";
    fs::create_directories( projectDir );
    fs::path proPath = projectDir / "xsig_rewrite.kicad_pro";

    {
        std::ofstream seed( proPath );
        seed << R"({"meta":{"version":3}})";
    }

    auto saveWith = [&]( XSIGNALS_MODE aMode, double aGridRotation,
                         const std::map<wxString, wxString>& aNames = {} ) -> nlohmann::json
    {
        {
            SETTINGS_MANAGER mgr;
            BOOST_REQUIRE( mgr.LoadProject( wxString( proPath.string() ), true ) );
            mgr.Prj().GetProjectFile().m_XSignals.m_Mode = aMode;
            mgr.Prj().GetProjectFile().m_XSignals.m_ChainNames = aNames;
            mgr.Prj().GetProjectFile().m_GridRotationDeg = aGridRotation;   // force a real save
            BOOST_REQUIRE( mgr.SaveProject() );
            mgr.UnloadProject( &mgr.Prj(), false );
        }

        std::ifstream in( proPath );
        return nlohmann::json::parse( in );
    };

    nlohmann::json saved = saveWith( XSIGNALS_MODE::OFF, 5.0 );
    BOOST_CHECK( saved.contains( "board" ) );
    BOOST_CHECK( !saved.contains( "kicad_custom_xsignals" ) );

    saved = saveWith( XSIGNALS_MODE::AUTO, 6.0, { { wxS( "/DQ0_R" ), wxS( "BL0_DQ0" ) } } );
    BOOST_REQUIRE( saved.contains( "kicad_custom_xsignals" ) );
    BOOST_CHECK_EQUAL( saved["kicad_custom_xsignals"]["mode"].get<std::string>(), "auto" );
    BOOST_CHECK( saved["kicad_custom_xsignals"]["chain_names"].contains( "/DQ0_R" ) );

    // The name removed: gone from the file, not merged back from the old copy.
    saved = saveWith( XSIGNALS_MODE::AUTO, 7.0 );
    BOOST_REQUIRE( saved.contains( "kicad_custom_xsignals" ) );
    BOOST_CHECK( saved["kicad_custom_xsignals"]["chain_names"].empty() );

    saved = saveWith( XSIGNALS_MODE::OFF, 8.0 );
    BOOST_REQUIRE( saved.contains( "kicad_custom_xsignals" ) );
    BOOST_CHECK( !saved["kicad_custom_xsignals"].contains( "mode" ) );

    SETTINGS_MANAGER mgr;
    BOOST_REQUIRE( mgr.LoadProject( wxString( proPath.string() ), true ) );
    BOOST_CHECK( mgr.Prj().GetProjectFile().m_XSignals.m_Mode == XSIGNALS_MODE::OFF );
}


BOOST_AUTO_TEST_CASE( XSignalsRoundTrip )
{
    fs::path projectDir = m_tempDir / "xsig_rt";
    fs::create_directories( projectDir );
    fs::path proPath = projectDir / "xsig_rt.kicad_pro";

    {
        std::ofstream proFile( proPath );
        proFile << R"({ "meta": { "filename": "xsig_rt.kicad_pro", "version": 3 },
                        "rotated_grid": { "angle_deg": 21.0 },
                        "kicad_custom_xsignals": { "version": 1, "mode": "auto",
                            "chain_names": { "/DQ0_R": "BL0_DQ0" },
                            "terminals": { "BL0_DQ0": [ "U1.A3", "U5.B2" ] } } })";
    }

    {
        SETTINGS_MANAGER settingsManager;
        settingsManager.LoadProject( wxString( proPath.string() ) );
        XSIGNALS_SETTINGS& xs = settingsManager.Prj().GetProjectFile().m_XSignals;

        BOOST_CHECK( xs.m_Mode == XSIGNALS_MODE::AUTO );
        BOOST_REQUIRE_EQUAL( xs.m_ChainNames.size(), 1u );
        BOOST_CHECK_EQUAL( xs.m_ChainNames[wxS( "/DQ0_R" )], wxS( "BL0_DQ0" ) );
        BOOST_REQUIRE_EQUAL( xs.m_Terminals.size(), 1u );
        BOOST_CHECK_EQUAL( xs.m_Terminals[wxS( "BL0_DQ0" )].first, wxS( "U1.A3" ) );
        BOOST_CHECK_EQUAL( xs.m_Terminals[wxS( "BL0_DQ0" )].second, wxS( "U5.B2" ) );

        xs.m_Mode = XSIGNALS_MODE::MARKED;
        settingsManager.SaveProject();
    }

    {
        std::ifstream  in( proPath );
        nlohmann::json saved = nlohmann::json::parse( in );
        const nlohmann::json& xs = saved["kicad_custom_xsignals"];

        BOOST_CHECK_EQUAL( xs["version"].get<int>(), 1 );
        BOOST_CHECK_EQUAL( xs["mode"].get<std::string>(), "marked" );
        BOOST_CHECK_EQUAL( xs["chain_names"]["/DQ0_R"].get<std::string>(), "BL0_DQ0" );
        BOOST_CHECK_EQUAL( xs["terminals"]["BL0_DQ0"][0].get<std::string>(), "U1.A3" );
        BOOST_CHECK_EQUAL( xs["terminals"]["BL0_DQ0"][1].get<std::string>(), "U5.B2" );
        BOOST_CHECK_CLOSE( saved["rotated_grid"]["angle_deg"].get<double>(), 21.0, 1e-9 );
        BOOST_CHECK( saved.contains( "meta" ) );
    }

    {
        SETTINGS_MANAGER settingsManager;
        settingsManager.LoadProject( wxString( proPath.string() ) );
        BOOST_CHECK( settingsManager.Prj().GetProjectFile().m_XSignals.m_Mode == XSIGNALS_MODE::MARKED );
    }
}


BOOST_AUTO_TEST_CASE( XSignalsUnknownModeIsOff )
{
    XSIGNALS_SETTINGS xs;
    xs.m_Mode = XSIGNALS_MODE::AUTO;

    BOOST_CHECK_NO_THROW( xs.FromJson( nlohmann::json::parse(
            R"({ "version": 1, "mode": "bogus", "chain_names": [ 1, 2 ], "terminals": { "X": [ "U1.1" ] } })" ) ) );
    BOOST_CHECK( xs.m_Mode == XSIGNALS_MODE::OFF );
    BOOST_CHECK( xs.m_ChainNames.empty() );
    BOOST_CHECK( xs.m_Terminals.empty() );

    BOOST_CHECK_NO_THROW( xs.FromJson( nlohmann::json( 42 ) ) );
    BOOST_CHECK( xs.m_Mode == XSIGNALS_MODE::OFF );
}


BOOST_AUTO_TEST_CASE( XSignalsNewerVersionKeptVerbatim )
{
    fs::path projectDir = m_tempDir / "xsig_v2";
    fs::create_directories( projectDir );
    fs::path proPath = projectDir / "xsig_v2.kicad_pro";

    nlohmann::json future = nlohmann::json::parse( R"({ "version": 2, "mode": "auto", "future": 1 })" );

    {
        nlohmann::json pro = nlohmann::json::parse( R"({ "meta": { "filename": "xsig_v2.kicad_pro", "version": 3 } })" );
        pro["kicad_custom_xsignals"] = future;
        std::ofstream proFile( proPath );
        proFile << pro.dump( 2 );
    }

    {
        SETTINGS_MANAGER settingsManager;
        settingsManager.LoadProject( wxString( proPath.string() ) );
        PROJECT_FILE& projectFile = settingsManager.Prj().GetProjectFile();

        BOOST_CHECK( projectFile.m_XSignals.IsReadOnly() );
        BOOST_CHECK( projectFile.m_XSignals.m_Mode == XSIGNALS_MODE::OFF );

        projectFile.m_GridRotationDeg = 5.0;   // force a real save
        settingsManager.SaveProject();
    }

    std::ifstream  in( proPath );
    nlohmann::json saved = nlohmann::json::parse( in );
    BOOST_CHECK_EQUAL( saved["kicad_custom_xsignals"], future );
}


/**
 * PDN IR drop: the analyses are read from, and saved to, the top-level key "kicad_custom_pdn".
 */
BOOST_AUTO_TEST_CASE( PdnSettingsRoundTrip )
{
    fs::path projectDir = m_tempDir / "pdn_rt";
    fs::create_directories( projectDir );
    fs::path proPath = projectDir / "pdn_rt.kicad_pro";

    {
        std::ofstream proFile( proPath );
        proFile << R"({ "meta": { "filename": "pdn_rt.kicad_pro", "version": 3 },
                        "kicad_custom_pdn": { "version": 1, "analyses": [
                            { "name": "3V3 rail", "net": "+3V3", "return_net": "GND",
                              "temperature_c": 40.0, "resistivity_ohm_m": 1.72e-8,
                              "plating_mm": 0.025, "mesh_max_edge_mm": 0.5,
                              "sources": [ { "ref": "U1", "uuid": "11111111-1111-1111-1111-111111111111",
                                             "pads": [ "2" ], "volts": 3.3 } ],
                              "sinks": [ { "ref": "U5", "uuid": "55555555-5555-5555-5555-555555555555",
                                           "pads": [], "amps": 0.8, "min_volts": 3.135 } ] } ] } })";
    }

    {
        SETTINGS_MANAGER settingsManager;
        BOOST_REQUIRE( settingsManager.LoadProject( wxString( proPath.string() ) ) );
        PDN_SETTINGS& pdn = settingsManager.Prj().GetProjectFile().m_PdnSettings;

        BOOST_CHECK( !pdn.IsReadOnly() );
        BOOST_REQUIRE_EQUAL( pdn.m_Analyses.size(), 1u );

        PDN_ANALYSIS_SETTINGS& a = pdn.m_Analyses[0];
        BOOST_CHECK_EQUAL( a.m_Name, wxS( "3V3 rail" ) );
        BOOST_CHECK_EQUAL( a.m_Net, wxS( "+3V3" ) );
        BOOST_CHECK_EQUAL( a.m_ReturnNet, wxS( "GND" ) );
        BOOST_CHECK_CLOSE( a.m_TemperatureC, 40.0, 1e-9 );
        BOOST_CHECK_CLOSE( a.m_ResistivityOhmM, 1.72e-8, 1e-9 );
        BOOST_CHECK_CLOSE( a.m_PlatingMm, 0.025, 1e-9 );
        BOOST_CHECK_CLOSE( a.m_MeshMaxEdgeMm, 0.5, 1e-9 );

        BOOST_REQUIRE_EQUAL( a.m_Sources.size(), 1u );
        BOOST_CHECK_EQUAL( a.m_Sources[0].m_Ref, wxS( "U1" ) );
        BOOST_CHECK_EQUAL( a.m_Sources[0].m_Uuid, wxS( "11111111-1111-1111-1111-111111111111" ) );
        BOOST_REQUIRE_EQUAL( a.m_Sources[0].m_Pads.size(), 1u );
        BOOST_CHECK_EQUAL( a.m_Sources[0].m_Pads[0], wxS( "2" ) );
        BOOST_CHECK_CLOSE( a.m_Sources[0].m_Value, 3.3, 1e-9 );
        BOOST_CHECK( !a.m_Sources[0].m_MinVolts.has_value() );

        BOOST_REQUIRE_EQUAL( a.m_Sinks.size(), 1u );
        BOOST_CHECK_EQUAL( a.m_Sinks[0].m_Ref, wxS( "U5" ) );
        BOOST_CHECK( a.m_Sinks[0].m_Pads.empty() );
        BOOST_CHECK_CLOSE( a.m_Sinks[0].m_Value, 0.8, 1e-9 );
        BOOST_REQUIRE( a.m_Sinks[0].m_MinVolts.has_value() );
        BOOST_CHECK_CLOSE( *a.m_Sinks[0].m_MinVolts, 3.135, 1e-9 );

        a.m_Sinks[0].m_Value = 1.2;
        BOOST_REQUIRE( settingsManager.SaveProject() );
    }

    {
        std::ifstream  in( proPath );
        nlohmann::json saved = nlohmann::json::parse( in );
        const nlohmann::json& pdn = saved["kicad_custom_pdn"];

        BOOST_CHECK_EQUAL( pdn["version"].get<int>(), 1 );
        BOOST_CHECK_CLOSE( pdn["analyses"][0]["sinks"][0]["amps"].get<double>(), 1.2, 1e-9 );
        BOOST_CHECK( !pdn["analyses"][0]["sources"][0].contains( "min_volts" ) );
        BOOST_CHECK( saved.contains( "meta" ) );
        BOOST_CHECK_EQUAL( saved["meta"]["filename"].get<std::string>(), "pdn_rt.kicad_pro" );
    }

    {
        SETTINGS_MANAGER settingsManager;
        BOOST_REQUIRE( settingsManager.LoadProject( wxString( proPath.string() ) ) );
        PDN_SETTINGS& pdn = settingsManager.Prj().GetProjectFile().m_PdnSettings;
        BOOST_REQUIRE_EQUAL( pdn.m_Analyses.size(), 1u );
        BOOST_REQUIRE_EQUAL( pdn.m_Analyses[0].m_Sinks.size(), 1u );
        BOOST_CHECK_CLOSE( pdn.m_Analyses[0].m_Sinks[0].m_Value, 1.2, 1e-9 );
    }
}


BOOST_AUTO_TEST_CASE( PdnSettingsAbsentIsEmptyAndClean )
{
    fs::path projectDir = m_tempDir / "pdn_absent";
    fs::create_directories( projectDir );
    fs::path proPath = projectDir / "pdn_absent.kicad_pro";

    auto readFile = []( const fs::path& aPath )
    {
        std::ifstream in( aPath );
        std::stringstream buffer;
        buffer << in.rdbuf();
        return buffer.str();
    };

    // A canonical file written by this build, without the key.
    {
        std::ofstream seed( proPath );
        seed << R"({"meta":{"version":3}})";
        seed.close();

        SETTINGS_MANAGER mgr;
        BOOST_REQUIRE( mgr.LoadProject( wxString( proPath.string() ), true ) );
        BOOST_REQUIRE( mgr.SaveProject() );
        mgr.UnloadProject( &mgr.Prj(), false );
    }

    std::string before = readFile( proPath );
    BOOST_REQUIRE( before.find( "kicad_custom_pdn" ) == std::string::npos );

    SETTINGS_MANAGER mgr;
    BOOST_REQUIRE( mgr.LoadProject( wxString( proPath.string() ), true ) );

    PROJECT_FILE& projectFile = mgr.Prj().GetProjectFile();
    BOOST_CHECK( projectFile.m_PdnSettings.m_Analyses.empty() );
    BOOST_CHECK( !projectFile.m_PdnSettings.IsReadOnly() );
    BOOST_CHECK( projectFile.m_PdnSettings.ToJson() == nlohmann::json::object() );

    BOOST_CHECK( !projectFile.SaveToFile( wxString( projectDir.string() ) ) );
    BOOST_CHECK_EQUAL( before, readFile( proPath ) );
}


BOOST_AUTO_TEST_CASE( PdnSettingsNewerVersionKeptVerbatim )
{
    fs::path projectDir = m_tempDir / "pdn_v2";
    fs::create_directories( projectDir );
    fs::path proPath = projectDir / "pdn_v2.kicad_pro";

    nlohmann::json future = nlohmann::json::parse(
            R"({ "version": 2, "analyses": [ { "name": "x", "net": "+5V", "wires": 3 } ], "future": 1 })" );

    {
        nlohmann::json pro = nlohmann::json::parse( R"({ "meta": { "filename": "pdn_v2.kicad_pro", "version": 3 } })" );
        pro["kicad_custom_pdn"] = future;
        std::ofstream proFile( proPath );
        proFile << pro.dump( 2 );
    }

    {
        SETTINGS_MANAGER settingsManager;
        BOOST_REQUIRE( settingsManager.LoadProject( wxString( proPath.string() ) ) );
        PROJECT_FILE& projectFile = settingsManager.Prj().GetProjectFile();

        BOOST_CHECK( projectFile.m_PdnSettings.IsReadOnly() );
        BOOST_CHECK( projectFile.m_PdnSettings.m_Analyses.empty() );

        projectFile.m_GridRotationDeg = 5.0;   // force a real save
        BOOST_REQUIRE( settingsManager.SaveProject() );
    }

    std::ifstream  in( proPath );
    nlohmann::json saved = nlohmann::json::parse( in );
    BOOST_CHECK_EQUAL( saved["kicad_custom_pdn"], future );
}


BOOST_AUTO_TEST_CASE( PdnSettingsMalformedEntrySkipped )
{
    PDN_SETTINGS pdn;

    BOOST_CHECK_NO_THROW( pdn.FromJson( nlohmann::json::parse(
            R"({ "version": 1, "analyses": [ { "name": "a", "net": "+3V3",
                   "sinks": [ { "ref": "U2", "amps": "lots" }, { "ref": "U3", "amps": 0.5 } ] } ] })" ) ) );

    BOOST_REQUIRE_EQUAL( pdn.m_Analyses.size(), 1u );
    BOOST_REQUIRE_EQUAL( pdn.m_Analyses[0].m_Sinks.size(), 1u );
    BOOST_CHECK_EQUAL( pdn.m_Analyses[0].m_Sinks[0].m_Ref, wxS( "U3" ) );
    BOOST_CHECK_CLOSE( pdn.m_Analyses[0].m_Sinks[0].m_Value, 0.5, 1e-9 );

    BOOST_CHECK_NO_THROW( pdn.FromJson( nlohmann::json( 42 ) ) );
    BOOST_CHECK( pdn.m_Analyses.empty() );
}


BOOST_AUTO_TEST_SUITE_END()
