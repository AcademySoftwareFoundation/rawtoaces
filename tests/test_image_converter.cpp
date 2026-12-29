// SPDX-License-Identifier: Apache-2.0
// Copyright Contributors to the rawtoaces Project.

#ifdef WIN32
#    define WIN32_LEAN_AND_MEAN
#    include <windows.h>
#    undef RGB
#endif

#include "../src/cpp/rawtoaces_util/rawtoaces_util_priv.h"

// must be before <OpenImageIO/unittest.h>
#include <rawtoaces/image_converter.h>
#include <rawtoaces/rawtoaces_core.h>

#include <OpenImageIO/unittest.h>
#include <OpenImageIO/imagebufalgo.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <nlohmann/json.hpp>
#include <sstream>
#include <vector>
#include <ctime>
#include <algorithm>

#include "test_utils.h"
#include "test_utils_image_converter.h"

#ifdef WIN32
#    include <io.h>
#    include <process.h>
#    include <direct.h> // for _getcwd
#else
#    include <sys/stat.h> // for mkfifo
#    include <unistd.h>   // for getcwd
#endif

using namespace rta::util;

const std::string dng_test_file = RTA_TEST_MATERIALS_DIR
    "/blackmagic_cinema_camera_cinemadng.dng";

const std::string nef_test_file = RTA_TEST_MATERIALS_DIR "/BatteryPark.NEF";

std::string convert_linux_path_to_windows_path( const std::string &path )
{
    std::vector<std::string> segments;
    OIIO::Strutil::split( path, segments, ":" );

    for ( auto &segment: segments )
    {
        // Convert forward slashes to backslashes
        std::replace( segment.begin(), segment.end(), '/', '\\' );
        // Add drive letter
        segment = "c:" + segment;
    }

    return OIIO::Strutil::join( segments, ";" );
}

FILE *platform_popen( const char *command, const char *mode )
{
#ifdef WIN32
    return _popen( command, mode );
#else
    return popen( command, mode );
#endif
}

int platform_pclose( FILE *pipe )
{
#ifdef WIN32
    return _pclose( pipe );
#else
    int status = pclose( pipe );
    return WEXITSTATUS( status );
#endif
}

/// Executes a rawtoaces command with the given arguments and captures its output.
///
/// @param args Vector of command-line arguments to pass to rawtoaces (excluding program name).
///             For example, {"--list-cameras"} or {"--list-illuminants", "--verbose"}.
/// @param allow_failure If true, does not assert on non-zero exit status (useful for testing error conditions).
///
/// @return std::string containing the captured stdout and stderr output from the rawtoaces execution
std::string run_rawtoaces_command(
    const std::vector<std::string> &args, bool allow_failure = false )
{
    // Build the command line
    std::string command;
#ifdef WIN32
    command = "..\\src\\cpp\\rawtoaces\\Release\\rawtoaces.exe";
#else
    command = "../src/cpp/rawtoaces/rawtoaces";
#endif

    for ( const auto &arg: args )
    {
        command += " " + arg;
    }

    // Execute command using platform-specific functions, redirecting stderr to stdout
    // Both Windows and Unix/Linux use "2>&1" to redirect stderr to stdout
    std::string command_with_stderr = command + " 2>&1";
    FILE       *pipe = platform_popen( command_with_stderr.c_str(), "r" );
    OIIO_CHECK_ASSERT(
        pipe != nullptr && "Failed to execute rawtoaces command" );

    // Read output (now includes both stdout and stderr)
    std::string output;
    char        buffer[4096];
    while ( fgets( buffer, sizeof( buffer ), pipe ) != nullptr )
    {
        output += buffer;
    }

    // Get exit status and validate (unless allowing failure)
    int exit_status = platform_pclose( pipe );
    if ( !allow_failure )
    {
        OIIO_CHECK_EQUAL( exit_status, 0 );
    }

    return output;
}

#ifdef WIN32
std::string to_os_path( std::string linux_path )
{
    return convert_linux_path_to_windows_path( linux_path );
}
#else
std::string to_os_path( std::string linux_path )
{
    return linux_path;
}
#endif

/// @param is_WB_solved Whether the white balance coefficients are expected to
/// be calculated from the spectral data, or taken from elsewhere.
void assert_success_conversion(
    const std::string &output, bool is_WB_solved = true )
{
    // Assert that the command succeeded (no error messages)
    ASSERT_NOT_CONTAINS( output, "Failed to find" );
    ASSERT_NOT_CONTAINS( output, "ERROR" );
    ASSERT_NOT_CONTAINS( output, "Missing" );
    ASSERT_NOT_CONTAINS( output, "Failed to configure" );

    // Assert that processing completed successfully
    ASSERT_CONTAINS( output, "Processing file" );
    ASSERT_CONTAINS( output, "Configuring transform" );
    ASSERT_CONTAINS( output, "Loading image" );
    ASSERT_CONTAINS( output, "Saving image" );

    // Assert that white balance coefficients were calculated only if needed
    if ( is_WB_solved )
        ASSERT_CONTAINS( output, "White balance coefficients" );
    else
        ASSERT_NOT_CONTAINS( output, "White balance coefficients" );

    // Assert that IDT matrix was calculated
    ASSERT_CONTAINS( output, "Input Device Transform (IDT) matrix" );

    // Assert that image processing steps occurred
    ASSERT_CONTAINS( output, "Applying lens correction" );
    ASSERT_CONTAINS( output, "Applying transform matrix" );
    ASSERT_CONTAINS( output, "Applying scale" );

    // Assert that the correct input and output files were processed
    ASSERT_CONTAINS( output, "blackmagic_cinema_camera_cinemadng.dng" );
    ASSERT_CONTAINS( output, "blackmagic_cinema_camera_cinemadng_aces.exr" );
}

/// Verifies that collect_image_files can traverse a directory, identify valid RAW image files,
/// filter out unwanted file types, and organize them into batches for processing
void test_collect_image_files_directory()
{
    std::cout << std::endl
              << "test_collect_image_files_directory()" << std::endl;
    TestDirectory test_dir;
    test_dir.create_test_files();

    std::vector<std::string>              paths = { test_dir.path() };
    std::vector<std::vector<std::string>> batches =
        collect_image_files( paths );

    OIIO_CHECK_EQUAL(
        batches.size(),
        2 ); // Empty batch for file paths, one batch for directory
    OIIO_CHECK_EQUAL( batches[0].size(), 0 );
    OIIO_CHECK_EQUAL( batches[1].size(), 5 );

    // Check that the correct files are included
    std::vector<std::string> expected_files = {
        ( std::filesystem::path( test_dir.path() ) / "test1.raw" ).string(),
        ( std::filesystem::path( test_dir.path() ) / "test2.cr2" ).string(),
        ( std::filesystem::path( test_dir.path() ) / "test3.nef" ).string(),
        ( std::filesystem::path( test_dir.path() ) / "test4.dng" ).string(),
        ( std::filesystem::path( test_dir.path() ) / "symlink.raw" ).string()
    };

    for ( const auto &expected: expected_files )
    {
        bool found = false;
        for ( const auto &actual: batches[1] )
        {
            if ( actual == expected )
            {
                found = true;
                break;
            }
        }
        OIIO_CHECK_EQUAL( found, true );
    }
}

/// Ensures that when given a single file path (not a directory), collect_image_files
/// properly validates the file and creates a batch containing just that one file
void test_collect_image_files_single_file()
{
    std::cout << std::endl
              << "test_collect_image_files_single_file()" << std::endl;
    TestDirectory test_dir;
    std::string   test_file =
        ( std::filesystem::path( test_dir.path() ) / "test.raw" ).string();
    std::ofstream( test_file ).close();

    std::vector<std::string>              paths = { test_file };
    std::vector<std::vector<std::string>> batches =
        collect_image_files( paths );

    OIIO_CHECK_EQUAL( batches.size(), 1 );
    OIIO_CHECK_EQUAL( batches[0].size(), 1 );
    OIIO_CHECK_EQUAL( batches[0][0], test_file );
}

/// Verifies that collect_image_files skips nonexistent paths and creates no batches for them.
void test_collect_image_files_nonexistent_path()
{
    std::cout << std::endl
              << "test_collect_image_files_nonexistent_path()" << std::endl;
    std::vector<std::string>              paths = { "nonexistent_path" };
    std::vector<std::vector<std::string>> batches =
        collect_image_files( paths );

    OIIO_CHECK_EQUAL( batches.size(), 1 ); // Empty batch for file paths
}

/// Ensures that when given an empty directory, collect_image_files creates no batches
void test_collect_image_files_empty_directory()
{
    std::cout << std::endl
              << "test_collect_image_files_empty_directory()" << std::endl;
    TestDirectory test_dir;

    std::vector<std::string>              paths = { test_dir.path() };
    std::vector<std::vector<std::string>> batches =
        collect_image_files( paths );

    OIIO_CHECK_EQUAL(
        batches.size(),
        2 ); // Empty batch for file paths, one batch for directory
    OIIO_CHECK_EQUAL( batches[0].size(), 0 );
    OIIO_CHECK_EQUAL( batches[1].size(), 0 );
}

/// Verifies that when a directory contains only files that should be filtered out
/// (like .DS_Store, .jpg, .exr)
void test_collect_image_files_directory_with_only_filtered_files()
{
    std::cout << std::endl
              << "test_collect_image_files_directory_with_only_filtered_files()"
              << std::endl;
    TestDirectory test_dir;
    test_dir.create_filtered_files_only();

    std::vector<std::string>              paths = { test_dir.path() };
    std::vector<std::vector<std::string>> batches =
        collect_image_files( paths );

    OIIO_CHECK_EQUAL(
        batches.size(),
        2 ); // Empty batch for file paths, one batch for directory
    OIIO_CHECK_EQUAL( batches[0].size(), 0 );
    OIIO_CHECK_EQUAL( batches[1].size(), 0 );
}

/// Tests collect_image_files with multiple input paths (files and directories)
/// to ensure it properly creates separate batches for each input path
void test_collect_image_files_multiple_paths()
{
    std::cout << std::endl
              << "test_collect_image_files_multiple_paths()" << std::endl;

    // Create test directories using TestDirectory (automatic cleanup)
    TestDirectory test_dir1;
    test_dir1.create_valid_files( { "file1.raw", "file2.cr2" } );

    TestDirectory test_dir2;
    test_dir2.create_valid_files( { "file3.nef", "file4.dng" } );

    // Create additional directories for single files
    TestDirectory test_dir3;
    test_dir3.create_valid_files( { "single_1.raw", "single_2.raw" } );

    TestDirectory test_dir4;
    test_dir4.create_valid_files( { "single_3.raw" } );

    // Get paths to individual test files
    std::string single_file_1 =
        ( std::filesystem::path( test_dir3.path() ) / "single_1.raw" ).string();
    std::string single_file_2 =
        ( std::filesystem::path( test_dir3.path() ) / "single_2.raw" ).string();
    std::string single_file_3 =
        ( std::filesystem::path( test_dir4.path() ) / "single_3.raw" ).string();

    // Test with multiple paths
    std::vector<std::string> paths = { single_file_1,
                                       test_dir1.path(),
                                       test_dir2.path(),
                                       single_file_2,
                                       single_file_3 };

    std::vector<std::vector<std::string>> batches =
        collect_image_files( paths );

    // Resulting batches should look like this:
    // [
    //     [ single_file_1, single_file_2, single_file_3 ], // all files from single file paths
    //     [ file1.raw, file2.cr2 ],
    //     [ file3.nef, file4.dng ]
    // ]

    // Should have 5 batches (one for each input path)
    OIIO_CHECK_EQUAL( batches.size(), 3 );

    // First batch should have 1 file (single_file_1)
    OIIO_CHECK_EQUAL( batches[0].size(), 3 );
    OIIO_CHECK_EQUAL( batches[0][0], single_file_1 );
    OIIO_CHECK_EQUAL( batches[0][1], single_file_2 );
    OIIO_CHECK_EQUAL( batches[0][2], single_file_3 );

    // Second batch should have 2 files from test_dir1
    OIIO_CHECK_EQUAL( batches[1].size(), 2 );

    // Third batch should have 2 files from test_dir2
    OIIO_CHECK_EQUAL( batches[2].size(), 2 );
}

/// Tests collect_image_files with mixed valid and invalid paths
/// to ensure it skips invalid paths but processes valid ones
void test_collect_image_files_mixed_valid_invalid_paths()
{
    std::cout << std::endl
              << "test_collect_image_files_mixed_valid_invalid_paths()"
              << std::endl;

    TestDirectory test_dir;
    test_dir.create_valid_files( { "file1.raw" } );

    // Test with valid directory, invalid path, and valid file
    std::vector<std::string> paths = {
        test_dir.path(),
        "nonexistent_path",
        ( std::filesystem::path( test_dir.path() ) / "file1.raw" ).string()
    };
    std::vector<std::vector<std::string>> batches =
        collect_image_files( paths );

    // Should have 2 batches (valid directory + valid file, invalid path skipped)
    OIIO_CHECK_EQUAL( batches.size(), 2 );

    // First batch should have 1 file from the directory
    OIIO_CHECK_EQUAL( batches[0].size(), 1 );

    // Second batch should have 1 file (the single file)
    OIIO_CHECK_EQUAL( batches[1].size(), 1 );
}

/// Tests parsing of RAW extensions from a mixed OIIO extension list
void test_parse_raw_extensions()
{
    std::cout << std::endl << "test_parse_raw_extensions()" << std::endl;

    // Mixed valid and invalid entries
    const std::string extensionlist =
        "raw:cr2,NEF,dng;"
        "jpeg:jpg,jpeg;"
        "invalidentry;"
        "raw:RAF";

    const std::set<std::string> exts =
        rta::util::parse_raw_extensions( extensionlist );

    // Should include only RAW extensions, normalized
    OIIO_CHECK_EQUAL( exts.count( ".cr2" ), 1 );
    OIIO_CHECK_EQUAL( exts.count( ".nef" ), 1 );
    OIIO_CHECK_EQUAL( exts.count( ".dng" ), 1 );
    OIIO_CHECK_EQUAL( exts.count( ".raf" ), 1 );

    // Should exclude non-RAW formats
    OIIO_CHECK_EQUAL( exts.count( ".jpg" ), 0 );
    OIIO_CHECK_EQUAL( exts.count( ".jpeg" ), 0 );
}

/// Tests database_paths with no environment variables set (uses default paths)
void test_database_paths_default()
{
    std::cout << std::endl << "test_database_paths_default()" << std::endl;
    // Clear environment variables to test default behavior
    unset_env_var( "RAWTOACES_DATA_PATH" );
    unset_env_var( "AMPAS_DATA_PATH" );

    std::vector<std::string> paths = database_paths();

    // Should have at least one default path
    OIIO_CHECK_EQUAL( paths.empty(), false );

// On Unix systems, should have both new and legacy paths
#if defined( WIN32 )
    // On Windows, should have just the current directory
    OIIO_CHECK_EQUAL( paths.size(), 1 );
    OIIO_CHECK_EQUAL( paths[0], "." );
#elif defined( __APPLE__ )
    OIIO_CHECK_EQUAL( paths.size(), 3 );
    OIIO_CHECK_EQUAL( paths[0], "/usr/local/share/rawtoaces/data" );
    OIIO_CHECK_EQUAL( paths[1], "/opt/homebrew/share/rawtoaces/data" );
    OIIO_CHECK_EQUAL( paths[2], "/usr/local/include/rawtoaces/data" );
#else
    OIIO_CHECK_EQUAL( paths.size(), 2 );
    OIIO_CHECK_EQUAL( paths[0], "/usr/local/share/rawtoaces/data" );
    OIIO_CHECK_EQUAL( paths[1], "/usr/local/include/rawtoaces/data" );
#endif
}

/// Tests database_paths with RAWTOACES_DATA_PATH environment variable set
void test_database_paths_rawtoaces_env()
{
    std::cout << std::endl
              << "test_database_paths_rawtoaces_env()" << std::endl;
    set_env_var(
        "RAWTOACES_DATA_PATH", to_os_path( "/custom/path1:/custom/path2" ) );
    unset_env_var( "AMPAS_DATA_PATH" );

    std::vector<std::string> paths = database_paths();

    OIIO_CHECK_EQUAL( paths.size(), 2 );
    OIIO_CHECK_EQUAL( paths[0], to_os_path( "/custom/path1" ) );
    OIIO_CHECK_EQUAL( paths[1], to_os_path( "/custom/path2" ) );

    // Clean up
    unset_env_var( "RAWTOACES_DATA_PATH" );
}

/// Tests database_paths with deprecated AMPAS_DATA_PATH environment variable
void test_database_paths_ampas_env()
{
    std::cout << std::endl << "test_database_paths_ampas_env()" << std::endl;
    // Set AMPAS_DATA_PATH (deprecated)
    unset_env_var( "RAWTOACES_DATA_PATH" );
    set_env_var(
        "AMPAS_DATA_PATH",
        to_os_path( "/deprecated/path1:/deprecated/path2" ) );

    std::vector<std::string> paths = database_paths();

    OIIO_CHECK_EQUAL( paths.size(), 2 );
    OIIO_CHECK_EQUAL( paths[0], to_os_path( "/deprecated/path1" ) );
    OIIO_CHECK_EQUAL( paths[1], to_os_path( "/deprecated/path2" ) );

    // Clean up
    unset_env_var( "AMPAS_DATA_PATH" );
}

/// Tests database_paths with both environment variables set (RAWTOACES_DATA_PATH should take precedence)
void test_database_paths_both_env()
{
    std::cout << std::endl << "test_database_paths_both_env()" << std::endl;
    // Set both environment variables
    set_env_var(
        "RAWTOACES_DATA_PATH",
        to_os_path( "/preferred/path1:/preferred/path2" ) );
    set_env_var(
        "AMPAS_DATA_PATH",
        to_os_path( "/deprecated/path1:/deprecated/path2" ) );

    std::vector<std::string> paths = database_paths();

    // RAWTOACES_DATA_PATH should take precedence
    OIIO_CHECK_EQUAL( paths.size(), 2 );
    OIIO_CHECK_EQUAL( paths[0], to_os_path( "/preferred/path1" ) );
    OIIO_CHECK_EQUAL( paths[1], to_os_path( "/preferred/path2" ) );

    // Clean up
    unset_env_var( "RAWTOACES_DATA_PATH" );
    unset_env_var( "AMPAS_DATA_PATH" );
}

/// Tests database_paths with override_path parameter (--data-dir functionality)
/// Verifies that override_path takes precedence over environment variables
void test_database_paths_override_path()
{
    std::cout << std::endl
              << "test_database_paths_override_path()" << std::endl;
    // Set environment variables to ensure they are overridden

    set_env_var( "RAWTOACES_DATA_PATH", to_os_path( "/env/path1:/env/path2" ) );
    set_env_var(
        "AMPAS_DATA_PATH",
        to_os_path( "/deprecated/path1:/deprecated/path2" ) );

    // Test with override path - should take precedence over environment variables
    std::string override_path =
        to_os_path( "/override/path1:/override/path2:/override/path3" );
    std::vector<std::string> paths = database_paths( override_path );

    // Should have 3 paths from override
    OIIO_CHECK_EQUAL( paths.size(), 3 );
    OIIO_CHECK_EQUAL( paths[0], to_os_path( "/override/path1" ) );
    OIIO_CHECK_EQUAL( paths[1], to_os_path( "/override/path2" ) );
    OIIO_CHECK_EQUAL( paths[2], to_os_path( "/override/path3" ) );

    // Test with empty override path - should fall back to environment variables
    paths = database_paths( "" );

    // Should have 2 paths from RAWTOACES_DATA_PATH environment variable
    OIIO_CHECK_EQUAL( paths.size(), 2 );
    OIIO_CHECK_EQUAL( paths[0], to_os_path( "/env/path1" ) );
    OIIO_CHECK_EQUAL( paths[1], to_os_path( "/env/path2" ) );

    // Clean up
    unset_env_var( "RAWTOACES_DATA_PATH" );
    unset_env_var( "AMPAS_DATA_PATH" );
}

/// Tests convert_linux_path_to_windows_path utility function
void test_convert_linux_path_to_windows_path()
{
    std::cout << std::endl
              << "test_convert_linux_path_to_windows_path()" << std::endl;

    // Test single path with forward slashes
    std::string result =
        convert_linux_path_to_windows_path( "/usr/local/share" );
    OIIO_CHECK_EQUAL( result, "c:\\usr\\local\\share" );

    // Test multiple paths separated by ':'
    result = convert_linux_path_to_windows_path( "/path1:/path2:/path3" );
    OIIO_CHECK_EQUAL( result, "c:\\path1;c:\\path2;c:\\path3" );
}

/// Tests empty path passed to make_output_path
void test_empty_input_path()
{
    std::cout << "\n" << __FUNCTION__ << std::endl;

    std::string    path = "";
    ImageConverter converter;
    bool           success = converter.make_output_path( path );
    OIIO_CHECK_ASSERT( !success );
    OIIO_CHECK_ASSERT(
        converter.status == ImageConverter::Status::EmptyInputFilename );
    ASSERT_CONTAINS(
        converter.last_error_message, "Empty input path provided." );
}

/// Tests fix_metadata with both Make and Model attributes
void test_fix_metadata_all_attributes()
{
    std::cout << std::endl
              << "test_fix_metadata_both_attributes()" << std::endl;
    OIIO::ImageSpec spec;

    // Add both original attributes
    spec["Make"]    = "Sony";
    spec["Model"]   = "A7R IV";
    spec["FNumber"] = 2.8f;

    // Call fix_metadata
    fix_metadata( spec );

    // Check that all destinations were created with correct values
    OIIO_CHECK_EQUAL( spec.get_string_attribute( "cameraMake" ), "Sony" );
    OIIO_CHECK_EQUAL( spec.get_string_attribute( "cameraModel" ), "A7R IV" );
    OIIO_CHECK_EQUAL( spec.get_float_attribute( "aperture" ), 2.8f );

    // Check that all originals were removed
    OIIO_CHECK_EQUAL( spec.find_attribute( "Make" ), nullptr );
    OIIO_CHECK_EQUAL( spec.find_attribute( "Model" ), nullptr );
    OIIO_CHECK_EQUAL( spec.find_attribute( "FNumber" ), nullptr );
}

/// Tests fix_metadata when destination already exists (should not overwrite or remove source)
void test_fix_metadata_destination_exists()
{
    std::cout << std::endl
              << "test_fix_metadata_destination_exists()" << std::endl;
    OIIO::ImageSpec spec;

    // Add both original and destination attributes
    spec["Make"]       = "Canon";
    spec["cameraMake"] = "Nikon"; // Pre-existing destination

    // Call fix_metadata
    fix_metadata( spec );

    // Check that destination was not overwritten
    OIIO_CHECK_EQUAL( spec.get_string_attribute( "cameraMake" ), "Nikon" );

    // Check that original "Make" was NOT removed (because destination exists)
    OIIO_CHECK_EQUAL( spec.get_string_attribute( "Make" ), "Canon" );
}

/// Tests fix_metadata when source doesn't exist (should do nothing)
void test_fix_metadata_source_missing()
{
    std::cout << std::endl << "test_fix_metadata_source_missing()" << std::endl;
    OIIO::ImageSpec spec;

    // Don't add any "Make" or "Model" attributes

    // Call fix_metadata
    fix_metadata( spec );

    // Check that no attributes were created
    OIIO_CHECK_EQUAL( spec.find_attribute( "cameraMake" ), nullptr );
    OIIO_CHECK_EQUAL( spec.find_attribute( "cameraModel" ), nullptr );
}

void test_combine_make_model()
{
    std::cout << "\n" << __FUNCTION__ << std::endl;

    std::string result = combine_make_model( "MAKE", "MODEL" );
    OIIO_CHECK_EQUAL( result, "MAKE MODEL" );

    result = combine_make_model( "Make", "MAKE MODEL" );
    OIIO_CHECK_EQUAL( result, "MAKE MODEL" );

    result = combine_make_model( "MAKE", "MAKEMODEL" );
    OIIO_CHECK_EQUAL( result, "MAKE MAKEMODEL" );

    result = combine_make_model( "MAKE_LONGER_THEN_MODEL", "MODEL" );
    OIIO_CHECK_EQUAL( result, "MAKE_LONGER_THEN_MODEL MODEL" );
}

void test_empty_aliases()
{
    std::cout << "\n" << __FUNCTION__ << std::endl;

    TestFixture fixture;
    auto       &test_dir = fixture.with_camera( "Canon", "EOS_R6" )
                         .with_aliases( {}, {}, true )
                         .without_training()
                         .without_observer()
                         .build();

    rta::core::SpectralSolver solver(
        { "/bad/path", test_dir.get_database_path() } );

    std::map<std::string, std::string> make_aliases;
    std::map<
        std::string,
        std::map<std::string, std::pair<std::string, std::string>>>
        model_aliases;

    bool result;
    auto output = capture_stderr( [&]() {
        result =
            solver.collect_aliases( "camera", make_aliases, model_aliases );
    } );

    OIIO_CHECK_ASSERT( result );
    OIIO_CHECK_ASSERT( make_aliases.empty() );
    OIIO_CHECK_ASSERT( model_aliases.empty() );
    ASSERT_CONTAINS( output, "Warning: the alias file " );
    ASSERT_CONTAINS( output, " must contain the 'data' section." );
}

void test_collect_aliases()
{
    std::cout << "\n" << __FUNCTION__ << std::endl;

    TestFixture fixture1;
    auto       &test_dir1 = fixture1.with_camera( "Canon", "EOS_R6" )
                          .with_aliases( {}, {} )
                          .without_training()
                          .without_observer()
                          .build();

    TestFixture fixture2;
    auto       &test_dir2 =
        fixture2.with_camera( "Canon", "EOS_R6" )
            .with_aliases(
                { { "camera", "MAKE_SRC_MAKE", "MAKE_DST_MAKE" } },
                { { "camera",
                    "MODEL_SRC_MAKE",
                    "MODEL_SRC_MODEL",
                    "MODEL_DST_MAKE",
                    "MODEL_DST_MODEL" } } )
            .without_training()
            .without_observer()
            .build();

    TestFixture fixture3;
    auto       &test_dir3 =
        fixture3.with_camera( "Canon", "EOS_R6" )
            .with_aliases(
                { { "camera", "MAKE_SRC_MAKE", "MAKE_DST_MAKE_skip" } },
                { { "camera",
                    "MODEL_SRC_MAKE",
                    "MODEL_SRC_MODEL",
                    "MODEL_DST_MAKE",
                    "MODEL_DST_MODEL_skip" } } )
            .without_training()
            .without_observer()
            .build();

    rta::core::SpectralSolver solver( { "/bad/path",
                                        test_dir1.get_database_path(),
                                        test_dir2.get_database_path(),
                                        test_dir3.get_database_path() } );

    std::map<std::string, std::string> make_aliases;
    std::map<
        std::string,
        std::map<std::string, std::pair<std::string, std::string>>>
         model_aliases;
    bool result =
        solver.collect_aliases( "camera", make_aliases, model_aliases );

    OIIO_CHECK_ASSERT( result );
    OIIO_CHECK_EQUAL( make_aliases.size(), 1 );
    OIIO_CHECK_EQUAL( make_aliases["MAKE_SRC_MAKE"], "MAKE_DST_MAKE" );
    OIIO_CHECK_EQUAL( model_aliases.size(), 1 );
    OIIO_CHECK_EQUAL( model_aliases["MODEL_SRC_MAKE"].size(), 1 );
    OIIO_CHECK_EQUAL(
        model_aliases["MODEL_SRC_MAKE"]["MODEL_SRC_MODEL"].first,
        "MODEL_DST_MAKE" );
    OIIO_CHECK_EQUAL(
        model_aliases["MODEL_SRC_MAKE"]["MODEL_SRC_MODEL"].second,
        "MODEL_DST_MODEL" );
}

void test_get_supported_cameras( bool bad_alias )
{
    std::cout << "\n" << __FUNCTION__ << std::endl;

    std::string dst_make  = bad_alias ? "missing_make" : "Canon";
    std::string dst_model = bad_alias ? "missing_model" : "EOS_R6";

    // Create test directory with dynamic database
    // Store TestFixture to keep it alive for the test duration
    TestFixture fixture;
    auto       &test_dir = fixture.with_camera( "Canon", "EOS_R6" )
                         .with_camera( "Mamiya", "Mamiya 7" )
                         .with_aliases(
                             {},
                             { { "camera",
                                 "ALIAS_MAKE",
                                 "ALIAS_MODEL",
                                 dst_make,
                                 dst_model } } )
                         .without_training()
                         .without_observer()
                         .build();

    ImageConverter converter;
    converter.settings.database_directories = { test_dir.get_database_path() };

    std::vector<std::string> supported_cameras;

    auto output = capture_stderr(
        [&]() { supported_cameras = converter.get_supported_cameras(); } );

    // Check that both cameras are present (order doesn't matter)
    bool found_canon  = false;
    bool found_mamiya = false;
    bool found_alias  = false;
    for ( auto &camera: supported_cameras )
    {
        if ( camera == "Canon EOS_R6" )
            found_canon = true;
        if ( camera == "Mamiya 7" )
            found_mamiya = true;
        if ( camera == "ALIAS_MAKE ALIAS_MODEL (alias for Canon EOS_R6)" )
            found_alias = true;
    }

    OIIO_CHECK_EQUAL( supported_cameras.size(), bad_alias ? 2 : 3 );
    OIIO_CHECK_EQUAL( found_canon, true );
    OIIO_CHECK_EQUAL( found_mamiya, true );
    OIIO_CHECK_NE( found_alias, bad_alias );

    if ( bad_alias )
    {
        ASSERT_CONTAINS(
            output,
            "Warning: the alias ALIAS_MAKE ALIAS_MODEL "
            "points to a missing camera missing_make "
            "missing_model" );
    }
}

void test_find_camera_alias()
{
    std::cout << "\n" << __FUNCTION__ << std::endl;

    // Create test directory with dynamic database
    // Store TestFixture to keep it alive for the test duration
    TestFixture fixture;
    auto       &test_dir = fixture.with_camera( "Canon", "EOS_R6" )
                         .with_aliases(
                             { { "camera", "ALIAS_MAKE_1", "ALIAS_MAKE_2" },
                               { "camera", "ALIAS_MAKE_3", "ALIAS_MAKE_4" } },
                             { { "camera",
                                 "ALIAS_MAKE_2",
                                 "ALIAS_MODEL_1",
                                 "some_make",
                                 "some_model" },
                               { "camera",
                                 "ALIAS_MAKE_4",
                                 "ALIAS_MODEL_2",
                                 "Canon",
                                 "EOS_R6" } } )
                         .without_training()
                         .without_observer()
                         .build();

    rta::core::SpectralSolver solver( { test_dir.get_database_path() } );
    bool result = solver.find_camera( "ALIAS_MAKE_3", "ALIAS_MODEL_2" );

    OIIO_CHECK_ASSERT( result );
    OIIO_CHECK_EQUAL( solver.camera.manufacturer, "Canon" );
    OIIO_CHECK_EQUAL( solver.camera.model, "EOS_R6" );

    // Searching for a camera if already pre-selected follows a different
    // code path.
    result = solver.find_camera( "ALIAS_MAKE_3", "ALIAS_MODEL_2" );

    OIIO_CHECK_ASSERT( result );
    OIIO_CHECK_EQUAL( solver.camera.manufacturer, "Canon" );
    OIIO_CHECK_EQUAL( solver.camera.model, "EOS_R6" );
}

/// A camera data file which can not be loaded must not be used, even if the
/// make and model in its header match.
void test_find_camera_skips_invalid_files()
{
    std::cout << "\n" << __FUNCTION__ << std::endl;

    // The wavelength step changes from 5 to 6.
    TestFixture    fixture;
    nlohmann::json bad_data = { { "400", { 0.1, 0.1, 0.1 } },
                                { "405", { 0.2, 0.2, 0.2 } },
                                { "411", { 0.3, 0.3, 0.3 } } };
    auto          &test_dir = fixture
                         .with_camera(
                             "Brand",
                             "Model",
                             nlohmann::json::array( { "R", "G", "B" } ),
                             bad_data )
                         .build();

    rta::core::SpectralSolver solver( { test_dir.get_database_path() } );
    solver.verbosity = 1;

    // The second call checks that nothing is left from the first one.
    for ( size_t i = 0; i < 2; i++ )
    {
        bool        result = true;
        std::string output = capture_stderr(
            [&]() { result = solver.find_camera( "Brand", "Model" ); } );
        OIIO_CHECK_ASSERT( !result );
        OIIO_CHECK_EQUAL( solver.camera.data.size(), 0 );
        ASSERT_CONTAINS( output, "Inconsistent wavelength step" );
    }

    // A valid file for the same camera must be found.
    fixture.with_camera( "Brand", "Model" );
    capture_stderr( [&]() {
        OIIO_CHECK_ASSERT( solver.find_camera( "Brand", "Model" ) );
    } );
    OIIO_CHECK_EQUAL( solver.camera["R"].values.size(), 81 );
}

std::string run_rawtoaces_with_data_dir(
    std::vector<std::string> args, // Pass by value to avoid modifying original
    TestDirectory           &test_dir,
    bool                     use_dir_path_arg = false,
    bool                     allow_failure    = false )
{
    const std::string &datab_path = test_dir.get_database_path();

    if ( use_dir_path_arg )
    {
        args.push_back( "--data-dir" );
        args.push_back( datab_path );
        unset_env_var( "RAWTOACES_DATA_PATH" );
    }
    else
    {
        set_env_var( "RAWTOACES_DATA_PATH", datab_path );
    }

    std::string output = run_rawtoaces_command( args, allow_failure );

    if ( !use_dir_path_arg )
    {
        // Clean up environment variable
        unset_env_var( "RAWTOACES_DATA_PATH" );
    }

    return output;
}

/// This test verifies that when --list-formats is provided, the method
/// outputs the list of supported RAW input formats and then exits
void test_parse_parameters_list_formats()
{
    std::cout << std::endl
              << "test_parse_parameters_list_formats()" << std::endl;

    std::vector<std::string> args   = { "--list-formats" };
    std::string              output = run_rawtoaces_command( args );

    std::vector<std::string> lines;
    OIIO::Strutil::split( output, lines, "\n" );

    // Check for a few well-known RAW formats
    bool found_cr2 = false;
    bool found_dng = false;
    bool found_png = false;

    for ( const auto &line: lines )
    {
        if ( line == ".cr2" )
            found_cr2 = true;
        if ( line == ".dng" )
            found_dng = true;
        if ( line == ".png" )
            found_png = true;
    }

    OIIO_CHECK_EQUAL( found_cr2, true );
    OIIO_CHECK_EQUAL( found_dng, true );
    OIIO_CHECK_EQUAL( found_png, false );
}

/// This test verifies that when --list-cameras is provided, the method
/// calls get_supported_cameras() and outputs the camera list, then exits
void test_parse_parameters_list_cameras( bool use_dir_path_arg = false )
{
    std::cout << std::endl
              << "test_parse_parameters_list_cameras("
              << ( use_dir_path_arg ? "with data dir" : "without data dir" )
              << ")" << std::endl;

    // Create test directory with dynamic database
    // Store TestFixture to keep it alive for the test duration
    TestFixture fixture;
    auto       &test_dir = fixture.with_camera( "Canon", "EOS_R6" )
                         .with_camera( "Mamiya", "Mamiya 7" )
                         .without_training()
                         .without_observer()
                         .build();

    auto args = CommandBuilder().arg( "--list-cameras" ).build();
    auto output =
        run_rawtoaces_with_data_dir( args, test_dir, use_dir_path_arg );

    std::vector<std::string> lines = get_output_lines( output );

    OIIO_CHECK_EQUAL( lines.size(), 3 );
    OIIO_CHECK_EQUAL(
        lines[0],
        "Spectral sensitivity data is available for the following cameras:" );

    // Check that both cameras are present (order doesn't matter)
    bool found_canon = false, found_mamiya = false;
    for ( size_t i = 1; i < lines.size(); ++i )
    {
        if ( lines[i] == "Canon EOS_R6" )
            found_canon = true;
        if ( lines[i] == "Mamiya 7" )
            found_mamiya = true;
    }
    OIIO_CHECK_EQUAL( found_canon, true );
    OIIO_CHECK_EQUAL( found_mamiya, true );
}

/// This test verifies that when --list-illuminants is provided, the method
/// calls get_supported_illuminants() and outputs the illuminant list,
/// then exits
void test_parse_parameters_list_illuminants( bool use_dir_path_arg = false )
{
    std::cout << std::endl
              << "test_parse_parameters_list_illuminants()" << std::endl;

    // Create test directory with dynamic database
    TestFixture fixture;
    auto       &test_dir = fixture.with_illuminant( "my-illuminant" )
                         .without_training()
                         .without_observer()
                         .build();

    auto args = CommandBuilder().arg( "--list-illuminants" ).build();

    // Run the test with --list-illuminants argument using the dynamic database
    auto output =
        run_rawtoaces_with_data_dir( args, test_dir, use_dir_path_arg );

    std::vector<std::string> lines = get_output_lines( output );

    OIIO_CHECK_EQUAL( lines.size(), 4 );
    OIIO_CHECK_EQUAL( lines[0], "The following illuminants are supported:" );
    OIIO_CHECK_EQUAL( lines[1], "Day-light (e.g., D60, D6025)" );
    OIIO_CHECK_EQUAL( lines[2], "Blackbody (e.g., 3200K)" );
    OIIO_CHECK_EQUAL( lines[3], "my-illuminant" );
}

void check_parse_parameters_lens_correction(
    const char *params,
    bool        has_aberration,
    bool        has_distortion,
    bool        has_vignetting,
    bool        has_unknown )
{
    const char *const argv[] = { "filename", "--lens-correction", params };
    const int         argc   = sizeof( argv ) / sizeof( argv[0] );

    ImageConverter converter;

    OIIO::ArgParse parser;
    converter.init_parser( parser );

    parser.parse_args( argc, (const char **)argv );
    bool success;

    auto output = capture_stderr(
        [&]() { success = converter.parse_parameters( parser ); } );

    OIIO_CHECK_NE( success, has_unknown );

    if ( success )
    {
        OIIO_CHECK_EQUAL(
            converter.settings.lens_correction_types &&
                ImageConverter::Settings::LensCorrectionType::Aberration,
            has_aberration );
        OIIO_CHECK_EQUAL(
            converter.settings.lens_correction_types &&
                ImageConverter::Settings::LensCorrectionType::Distortion,
            has_distortion );
        OIIO_CHECK_EQUAL(
            converter.settings.lens_correction_types &&
                ImageConverter::Settings::LensCorrectionType::Vignetting,
            has_vignetting );
    }
    else
    {
        ASSERT_CONTAINS(
            converter.last_error_message, "Unknown lens correction mode '" );
    }
}

void test_parse_parameters_lens_correction()
{
#if ( RTA_ENABLE_LENSFUN )
    std::cout << "\n" << __FUNCTION__ << std::endl;

    check_parse_parameters_lens_correction( "cd", true, true, false, false );
    check_parse_parameters_lens_correction( "v", false, false, true, false );
    check_parse_parameters_lens_correction( "a", true, true, true, false );
    check_parse_parameters_lens_correction( "X", false, false, false, true );
#endif // ( RTA_ENABLE_LENSFUN )
}

/// Tests that automatic mode falls back to metadata if unavailable
void test_fallback_to_metadata()
{
    std::cout << "\n" << __FUNCTION__ << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir = fixture.build();

    // Create ImageSpec with camera make but no model
    auto image_spec = ImageSpecBuilder().camera( "Blackmagic", "" ).build();
    // Do not set cameraModel - this is what we're testing

    // Set up ImageConverter with spectral mode settings
    auto settings = SettingsBuilder()
                        .database( test_dir.get_database_path() )
                        .wb_method( "metadata" )
                        .mat_method( "auto" )
                        .build();

    ImageConverter converter;
    converter.settings = settings;

    // Create empty options list
    OIIO::ParamValueList options;

    bool success;
    auto output = capture_stderr( [&]() {
        // This should succeed and auto-detect the illuminant
        success = converter.configure( image_spec, options );
    } );

    OIIO_CHECK_ASSERT( success );

    // Assert on the expected warning on stderr
    ASSERT_CONTAINS( output, "Falling back to metadata matrix method." );
    ASSERT_CONTAINS(
        output, "Missing the camera model name in the file metadata" );
}

void check_prepare_transform_spectral(
    const OIIO::ImageSpec                     &image_spec,
    const rta::util::ImageConverter::Settings &settings,
    std::vector<double>                        WB_multipliers,
    bool                                       expected_result,
    const std::string                         &expected_illuminant,
    const std::string                         &expected_error,
    const std::vector<std::string>            &expected_warnings )
{
    bool                             success;
    std::string                      error_message;
    std::string                      found_illuminant;
    std::vector<std::vector<double>> transform_matrix;

    std::string output = capture_stderr( [&]() {
        // This should succeed and auto-detect the illuminant
        success = prepare_transform_spectral(
            image_spec,
            settings,
            WB_multipliers,
            transform_matrix,
            found_illuminant,
            error_message );
    } );

    OIIO_CHECK_EQUAL( success, expected_result );
    OIIO_CHECK_EQUAL( found_illuminant, expected_illuminant );
    ASSERT_CONTAINS( error_message, expected_error );

    for ( const auto &warning: expected_warnings )
    {
        ASSERT_CONTAINS( output, warning );
    }
}

/// Tests that prepare_transform_spectral fails when no camera manufacturer information is available (should fail)
void test_missing_camera_manufacturer()
{
    std::cout << std::endl << "test_missing_camera_manufacturer()" << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir = fixture.build();

    // Create a mock ImageSpec with no camera metadata
    auto image_spec = ImageSpecBuilder().build(); // No camera metadata

    // Configure settings with no custom camera info
    auto settings =
        SettingsBuilder().database( test_dir.get_database_path() ).build();

    // Test: Empty camera make via direct method call
    std::vector<double> WB_multipliers;

    check_prepare_transform_spectral(
        image_spec,
        settings,
        WB_multipliers,
        false,
        "",
        "Missing the camera manufacturer name in the file metadata",
        {} );
}

/// Tests that conversion fails when camera model is missing (should fail)
void test_empty_camera_model()
{
    std::cout << std::endl << "test_empty_camera_model()" << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir = fixture.build();

    // Create ImageSpec with camera make but no model
    auto image_spec = ImageSpecBuilder().camera( "Blackmagic", "" ).build();
    // Do not set cameraModel - this is what we're testing

    // Set up ImageConverter with spectral mode settings
    auto settings = SettingsBuilder()
                        .database( test_dir.get_database_path() )
                        .wb_method( "illuminant" )
                        .mat_method( "spectral" )
                        .build();

    ImageConverter converter;
    converter.settings = settings;

    // Create empty options list
    OIIO::ParamValueList options;

    // Call configure - error should be in last_error_message
    bool success = converter.configure( image_spec, options );

    OIIO_CHECK_ASSERT( !success );

    // Assert on the expected error message in last_error_message
    ASSERT_CONTAINS(
        converter.last_error_message,
        "Missing the camera model name in the file metadata" );
}

/// Tests that conversion fails when camera data is not found in database (should fail)
void test_camera_data_not_found()
{
    std::cout << std::endl << "test_camera_data_not_found()" << std::endl;

    // Create test directory with database (different camera than DNG)
    TestFixture fixture;
    auto       &test_dir = fixture.with_camera( "Canon", "EOS_R6" ).build();

    // Build command
    auto args = CommandBuilder()
                    .wb_method( "illuminant" )
                    .illuminant( "D65" )
                    .mat_method( "spectral" )
                    .input( dng_test_file )
                    .build();

    // This should fail with error message about camera data not found
    std::string output =
        run_rawtoaces_with_data_dir( args, test_dir, false, true );

    // Assert on the expected error messages
    // Util library errors now go to last_error_message, printed with "Reason:" prefix
    ASSERT_CONTAINS(
        output,
        "Failed to find spectral data for camera make: 'Blackmagic', model: 'Cinema Camera'." );
    ASSERT_CONTAINS( output, "Failed on file" );
}

/// Tests that conversion fails when training data is missing (should fail)
void test_missing_training_data()
{
    std::cout << std::endl << "test_missing_training_data()" << std::endl;

    // Create test directory with database (no training data)
    TestFixture fixture;
    auto       &test_dir = fixture.with_camera( "Blackmagic", "Cinema Camera" )
                         .without_training()
                         .build();

    // Build command
    auto args = CommandBuilder()
                    .wb_method( "illuminant" )
                    .illuminant( "D65" )
                    .mat_method( "spectral" )
                    .input( dng_test_file )
                    .build();

    // This should fail with error message about missing training data
    std::string output =
        run_rawtoaces_with_data_dir( args, test_dir, false, true );

    // Assert on the expected error message
    ASSERT_CONTAINS(
        output,
        "Failed to find training data 'training/training_spectral.json'." );
}

/// Tests that conversion fails when observer data is missing (should fail)
void test_missing_observer_data()
{
    std::cout << std::endl << "test_missing_observer_data()" << std::endl;

    // Create test directory with database (no observer data)
    TestFixture fixture;
    auto       &test_dir = fixture.with_camera( "Blackmagic", "Cinema Camera" )
                         .without_observer()
                         .build();

    // Build command
    auto args = CommandBuilder()
                    .wb_method( "illuminant" )
                    .illuminant( "D65" )
                    .mat_method( "spectral" )
                    .input( dng_test_file )
                    .build();

    // This should fail with error message about missing observer data
    std::string output =
        run_rawtoaces_with_data_dir( args, test_dir, false, true );

    // Assert on the expected error message
    ASSERT_CONTAINS( output, "Failed to find observer 'cmf/cmf_1931.json'." );
}

/// Tests that conversion fails when illuminant data is missing (should fail)
void test_missing_illuminant_data()
{
    std::cout << std::endl << "test_missing_illuminant_data()" << std::endl;

    // Create test directory with database (no illuminant)
    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    // Build command
    auto args = CommandBuilder()
                    .wb_method( "illuminant" )
                    .illuminant( "nonexistentilluminant" )
                    .mat_method( "spectral" )
                    .input( dng_test_file )
                    .build();

    // This should fail with error message about missing illuminant data
    std::string output =
        run_rawtoaces_with_data_dir( args, test_dir, false, true );

    // Assert on the expected error message
    ASSERT_CONTAINS( output, "Failed to find illuminant type" );
}

/// Tests that conversion fails when specified illuminant type is not found in illuminant data (should fail)
void test_illuminant_type_not_found()
{
    std::cout << std::endl << "test_illuminant_type_not_found()" << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    // Create a mock ImageSpec with camera metadata
    auto image_spec =
        ImageSpecBuilder().camera( "Blackmagic", "Cinema Camera" ).build();

    // Configure settings with illuminant that doesn't exist in the database
    auto settings =
        SettingsBuilder()
            .database( test_dir.get_database_path() )
            .illuminant( "A" ) // Request illuminant "A" which doesn't exist
            .build();

    // Test: Request an illuminant type that doesn't exist in the illuminant data
    std::vector<double> WB_multipliers;

    check_prepare_transform_spectral(
        image_spec,
        settings,
        WB_multipliers,
        false,
        "",
        "Failed to find illuminant type 'a'",
        {} );
}

/// Tests that invalid daylight color temperature values cause the application to exit with an error
void test_invalid_daylight_cct_exits()
{
    std::cout << std::endl << "test_invalid_daylight_cct_exits()" << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    // Test invalid CCT values that should cause exit(1) when passed as daylight illuminant
    int test_cases[] = { 39, 251, 3999, 25001, 0, -1, 30000 };

    // Create temporary output file path
    std::filesystem::path output_path =
        std::filesystem::temp_directory_path() / "test_invalid_cct_output.exr";

    for ( int test_case: test_cases )
    {
        // Build command with invalid CCT as daylight illuminant
        auto args = CommandBuilder()
                        .illuminant( "d" + std::to_string( test_case ) )
                        .wb_method( "illuminant" )
                        .mat_method( "spectral" )
                        .input( dng_test_file )
                        .output( output_path.string() )
                        .build();

        // This should fail with exit(1) and error message about CCT range
        std::string output =
            run_rawtoaces_with_data_dir( args, test_dir, false, true );

        // Assert on the expected error message
        ASSERT_CONTAINS(
            output,
            "The range of Correlated Color Temperature for Day Light should be from 4000 to 25000" );
    }
}

/// Tests that invalid blackbody color temperature values cause the application to exit with an error
void test_invalid_blackbody_cct_exits()
{
    std::cout << std::endl << "test_invalid_blackbody_cct_exits()" << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    // Test invalid CCT values that should cause exit(1) when passed as blackbody illuminant
    // Testing both too low (< 1500) and too high (>= 4000) cases
    int test_cases[] = { 1000, 500, 5000, 10000 };

    // Create temporary output file path
    std::filesystem::path output_path =
        std::filesystem::temp_directory_path() / "test_invalid_cct_output.exr";

    for ( int test_case: test_cases )
    {
        // Build command with invalid CCT as blackbody illuminant
        auto args = CommandBuilder()
                        .illuminant( std::to_string( test_case ) + "K" )
                        .wb_method( "illuminant" )
                        .mat_method( "spectral" )
                        .input( dng_test_file )
                        .output( output_path.string() )
                        .build();

        // This should fail with exit(1) and error message about CCT range
        std::string output =
            run_rawtoaces_with_data_dir( args, test_dir, false, true );

        // Assert on the expected error message
        ASSERT_CONTAINS(
            output,
            "The range of Color Temperature for BlackBody should be from 1500 to 3999" );
    }
}

/// Tests that auto-detection of illuminant works with 4-channel WB_multipliers and verbosity output
void test_auto_detect_illuminant_with_wb_multipliers()
{
    std::cout << std::endl
              << "test_auto_detect_illuminant_with_wb_multipliers()"
              << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    // Create a mock ImageSpec with camera metadata
    auto image_spec =
        ImageSpecBuilder().camera( "Blackmagic", "Cinema Camera" ).build();

    // Configure settings with empty illuminant (to trigger auto-detection)
    auto settings = SettingsBuilder()
                        .database( test_dir.get_database_path() )
                        .illuminant( "" ) // Empty to trigger auto-detection
                        .build();

    // Provide WB_multipliers with size 4 to exercise the 4-channel path
    std::vector<double> WB_multipliers = { 1.5, 1.0, 1.2, 1.0 }; // 4 channels

    check_prepare_transform_spectral(
        image_spec,
        settings,
        WB_multipliers,
        true,
        "d60",
        "",
        { "Warning: Directory '",
          "illuminant' does not exist.",
          "Found illuminant: 'd60'." } );
}

/// Tests that a warning is issued when a database location path points to a file instead of a directory
void test_database_location_not_directory_warning()
{
    std::cout << std::endl
              << "test_database_location_not_directory_warning()" << std::endl;

    // Create test directory
    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    // Create a file (not a directory) to use as database path
    std::filesystem::path file_path =
        std::filesystem::temp_directory_path() / "test_not_a_directory.txt";
    std::ofstream( file_path ).close();

    // Create a mock ImageSpec with camera metadata
    auto image_spec =
        ImageSpecBuilder().camera( "Blackmagic", "Cinema Camera" ).build();

    // Configure settings with file path (not directory) as database location
    ImageConverter::Settings settings;
    settings.database_directories = { file_path.string(),
                                      test_dir.get_database_path() };
    settings.illuminant           = ""; // Empty to trigger auto-detection
    settings.verbosity            = 1;

    // Make sure the transform is not in the cache, otherwise DB look up
    // will no be triggered.
    settings.disable_cache = true;

    // Provide WB_multipliers
    std::vector<double> WB_multipliers = { 1.5, 1.0, 1.2, 1.0 };

    check_prepare_transform_spectral(
        image_spec,
        settings,
        WB_multipliers,
        true,
        "d60",
        "",
        { "Warning: Database location '", "' is not a directory." } );

    // Clean up the test file
    std::filesystem::remove( file_path );
}

/// Tests that a warning is issued when a database location path does not exist.
void test_database_location_missing_warning()
{
    std::cout << "\n" << __FUNCTION__ << std::endl;

    // Create test directory
    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    std::filesystem::path directory_path =
        std::filesystem::temp_directory_path() / "missing_directory";

    // Create a mock ImageSpec with camera metadata
    auto image_spec =
        ImageSpecBuilder().camera( "Blackmagic", "Cinema Camera" ).build();

    // Configure settings with missing directory as database location
    ImageConverter::Settings settings;
    settings.database_directories = { directory_path.string(),
                                      test_dir.get_database_path() };
    settings.illuminant           = ""; // Empty to trigger auto-detection
    settings.verbosity            = 1;

    // Make sure the transform is not in the cache, otherwise DB look up
    // will no be triggered.
    settings.disable_cache = true;

    // Provide WB_multipliers
    std::vector<double> WB_multipliers = { 1.5, 1.0, 1.2, 1.0 };

    check_prepare_transform_spectral(
        image_spec,
        settings,
        WB_multipliers,
        true,
        "d60",
        "",
        { "Warning: Database location '", "' does not exist." } );
}

/// Tests that spectral data can be loaded using an absolute file path
void test_load_spectral_data_absolute_path()
{
    std::cout << std::endl
              << "test_load_spectral_data_absolute_path()" << std::endl;

    // Create test directory with database
    // Store TestFixture object (not just reference) to keep it alive
    TestFixture fixture;
    auto       &test_dir = fixture.without_observer().build();

    // Get the training file path - create_test_data_file returns the full path
    std::string training_file =
        test_dir.get_database_path() + "/training/training_spectral.json";

    // Verify file exists
    OIIO_CHECK_ASSERT( std::filesystem::exists( training_file ) );

    // Get absolute path to the file
    std::filesystem::path abs_path = std::filesystem::absolute( training_file );

    // Verify absolute path exists and is actually absolute
    OIIO_CHECK_ASSERT( std::filesystem::exists( abs_path ) );
    OIIO_CHECK_ASSERT( abs_path.is_absolute() );

    // Initialize solver with empty database directories (using absolute path)
    std::vector<std::string>  database_path = {};
    rta::core::SpectralSolver solver( database_path );

    // Load spectral data using absolute path - this should trigger the absolute path branch
    rta::core::SpectralData spectral_data;
    bool                    success =
        solver.load_spectral_data( abs_path.string(), spectral_data );

    OIIO_CHECK_ASSERT( success );
    OIIO_CHECK_ASSERT(
        spectral_data.data.find( "main" ) != spectral_data.data.end() );
}

/// Tests that external illuminant files that fail to load are skipped
void test_illuminant_file_load_failure()
{
    std::cout << std::endl
              << "test_illuminant_file_load_failure()" << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir = fixture.with_camera( "Blackmagic", "Cinema Camera" )
                         .with_illuminant( "other_type" )
                         .build();

    // Create invalid illuminant files (invalid JSON that will fail to load)
    std::string illuminant_dir = test_dir.get_database_path() + "/illuminant";
    std::filesystem::create_directories( illuminant_dir );

    std::string   invalid_file = illuminant_dir + "/invalid_illuminant.json";
    std::ofstream file( invalid_file );
    file << "invalid json content { broken }" << std::endl;
    file.close();

    // Create a mock ImageSpec with camera metadata
    auto image_spec =
        ImageSpecBuilder().camera( "Blackmagic", "Cinema Camera" ).build();

    // Configure settings to request a type that doesn't match any file
    auto settings = SettingsBuilder()
                        .database( test_dir.get_database_path() )
                        .illuminant( "nonexistent_type" )
                        .build();

    std::vector<double> WB_multipliers;

    check_prepare_transform_spectral(
        image_spec,
        settings,
        WB_multipliers,
        false,
        "",
        "Failed to find illuminant type 'nonexistent_type'",
        {} );
}

/// Tests that invalid illuminant files are skipped when populating all illuminants for auto-detection
void test_all_illuminants_skips_invalid_files()
{
    std::cout << std::endl
              << "test_all_illuminants_skips_invalid_files()" << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir = fixture.with_camera( "Blackmagic", "Cinema Camera" )
                         .with_illuminant( "test_illuminant" )
                         .build();

    // Create invalid illuminant files (invalid JSON that will fail to load)
    // Use a filename that sorts first to ensure it's processed
    std::string illuminant_dir = test_dir.get_database_path() + "/illuminant";
    std::filesystem::create_directories( illuminant_dir );

    std::string   invalid_file = illuminant_dir + "/00_invalid_illuminant.json";
    std::ofstream file( invalid_file );
    file << "invalid json content { broken }" << std::endl;
    file.close();

    // Use direct API to ensure we hit the code path
    std::vector<std::string>  database_path = { test_dir.get_database_path() };
    rta::core::SpectralSolver solver( database_path );
    solver.verbosity = 2; // Set verbosity > 1 to trigger the message

    // Find camera (required for find_illuminant(wb))
    bool found = solver.find_camera( "Blackmagic", "Cinema Camera" );
    OIIO_CHECK_ASSERT( found );

    // Call find_illuminant with WB to trigger _all_illuminants population
    std::vector<double> wb = { 1.5, 1.0, 1.2 };

    bool        success;
    std::string output = capture_stderr( [&]() {
        // This should succeed - auto-detection should skip invalid files and use built-in illuminants
        success = solver.find_illuminant( wb );
    } );

    // Should succeed (invalid file should be skipped during _all_illuminants population)
    OIIO_CHECK_ASSERT( success );

    // Assert on expected message
    ASSERT_CONTAINS(
        output,
        "The illuminant calculated to be the best match to the camera metadata is '" );
    ASSERT_CONTAINS( output, "'." );
}

/// Tests that find_illuminant fails when camera data doesn't have "main" key
void test_find_illuminant_camera_no_main_key()
{
    std::cout << std::endl
              << "test_find_illuminant_camera_no_main_key()" << std::endl;

    // Create solver without initializing camera
    std::vector<std::string>  database_path = {};
    rta::core::SpectralSolver solver( database_path );

    // Try to find illuminant with white balance vector without initializing camera
    std::vector<double> wb = { 1.0, 1.0, 1.0 };

    bool success = solver.find_illuminant( wb );

    // Should fail because camera is not initialized (no "main" key)
    OIIO_CHECK_ASSERT( !success );
    ASSERT_CONTAINS(
        solver.last_error_message,
        "Camera needs to be initialised prior to calling "
        "SpectralSolver::find_illuminant()." );
}

/// Tests that find_illuminant fails when camera data has "main" but with wrong size
void test_find_illuminant_camera_wrong_size()
{
    std::cout << std::endl
              << "test_find_illuminant_camera_wrong_size()" << std::endl;

    // Create test directory with database (with incorrect camera data)
    TestFixture fixture;
    auto       &test_dir = fixture
                         .with_camera(
                             "Test",
                             "Camera",
                             nlohmann::json::array( { "R", "G", "B", "D" } ) )
                         .without_training()
                         .without_observer()
                         .build(); // incorrect channel count

    std::vector<std::string>  database_path = { test_dir.get_database_path() };
    rta::core::SpectralSolver solver( database_path );

    // Find camera (this will load the camera with 4 channels)
    bool found = solver.find_camera( "Test", "Camera" );
    OIIO_CHECK_ASSERT( found );

    std::vector<double> wb = { 1.0, 1.0, 1.0 };

    bool success = solver.find_illuminant( wb );

    // Should fail because camera has wrong size (4 channels instead of 3)
    OIIO_CHECK_ASSERT( !success );
    ASSERT_CONTAINS(
        solver.last_error_message,
        "Camera needs to be initialised prior to calling "
        "SpectralSolver::find_illuminant()." );
}

/// Tests that verbosity level 1 does not print optimization reports or IDT matrix
void test_idt_verbosity_level_1()
{
    std::cout << std::endl << "test_idt_verbosity_level_1()" << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    // Use direct API
    std::vector<std::string>  database_path = { test_dir.get_database_path() };
    rta::core::SpectralSolver solver( database_path );
    solver.verbosity = 1;

    // Find camera
    bool found = solver.find_camera( "Blackmagic", "Cinema Camera" );
    OIIO_CHECK_ASSERT( found );

    // Find illuminant
    bool illum_found = solver.find_illuminant( "D65" );
    OIIO_CHECK_ASSERT( illum_found );

    // Load observer data
    bool observer_loaded = solver.load_spectral_data(
        test_dir.get_database_path() + "/cmf/cmf_1931.json", solver.observer );
    OIIO_CHECK_ASSERT( observer_loaded );

    // Load training data
    bool training_loaded = solver.load_spectral_data(
        test_dir.get_database_path() + "/training/training_spectral.json",
        solver.training_data );
    OIIO_CHECK_ASSERT( training_loaded );

    solver.calculate_WB();

    // Calculate IDT matrix and capture stderr
    bool        success;
    std::string output =
        capture_stderr( [&]() { success = solver.calculate_transform(); } );

    OIIO_CHECK_ASSERT( success );

    // Verbosity 1 should not print the detailed solver summary or IDT matrix
    ASSERT_NOT_CONTAINS( output, "Solver Summary" );
    ASSERT_NOT_CONTAINS( output, "The IDT matrix is" );
}

/// Tests that verbosity level 2 prints optimization report and IDT matrix
void test_idt_verbosity_level_2()
{
    std::cout << std::endl << "test_idt_verbosity_level_2()" << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    // Use direct API
    std::vector<std::string>  database_path = { test_dir.get_database_path() };
    rta::core::SpectralSolver solver( database_path );
    solver.verbosity = 2;

    // Find camera
    bool found = solver.find_camera( "Blackmagic", "Cinema Camera" );
    OIIO_CHECK_ASSERT( found );

    // Find illuminant
    bool illum_found = solver.find_illuminant( "D65" );
    OIIO_CHECK_ASSERT( illum_found );

    // Load observer data
    bool observer_loaded = solver.load_spectral_data(
        test_dir.get_database_path() + "/cmf/cmf_1931.json", solver.observer );
    OIIO_CHECK_ASSERT( observer_loaded );

    // Load training data
    bool training_loaded = solver.load_spectral_data(
        test_dir.get_database_path() + "/training/training_spectral.json",
        solver.training_data );
    OIIO_CHECK_ASSERT( training_loaded );

    solver.calculate_WB();

    // Calculate IDT matrix and capture stderr
    bool        success;
    std::string output =
        capture_stderr( [&]() { success = solver.calculate_transform(); } );

    OIIO_CHECK_ASSERT( success );

    // FullReport is not printed until level 3
    ASSERT_NOT_CONTAINS( output, "Solver Summary" );

    // Verify IDT matrix was calculated successfully
    const auto &IDT_matrix = solver.transform_matrix;
    OIIO_CHECK_EQUAL( IDT_matrix.size(), 3 );
    OIIO_CHECK_EQUAL( IDT_matrix[0].size(), 3 );
    OIIO_CHECK_EQUAL( IDT_matrix[1].size(), 3 );
    OIIO_CHECK_EQUAL( IDT_matrix[2].size(), 3 );
}

/// Tests that verbosity level 3 enables detailed minimizer progress output
void test_idt_verbosity_level_3()
{
    std::cout << std::endl << "test_idt_verbosity_level_3()" << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    // Use direct API
    std::vector<std::string>  database_path = { test_dir.get_database_path() };
    rta::core::SpectralSolver solver( database_path );
    solver.verbosity = 3;

    // Find camera
    bool found = solver.find_camera( "Blackmagic", "Cinema Camera" );
    OIIO_CHECK_ASSERT( found );

    // Find illuminant
    bool illum_found = solver.find_illuminant( "D65" );
    OIIO_CHECK_ASSERT( illum_found );

    // Load observer data
    bool observer_loaded = solver.load_spectral_data(
        test_dir.get_database_path() + "/cmf/cmf_1931.json", solver.observer );
    OIIO_CHECK_ASSERT( observer_loaded );

    // Load training data
    bool training_loaded = solver.load_spectral_data(
        test_dir.get_database_path() + "/training/training_spectral.json",
        solver.training_data );
    OIIO_CHECK_ASSERT( training_loaded );

    solver.calculate_WB();

    // Calculate IDT matrix and capture stderr
    bool        success;
    std::string output =
        capture_stderr( [&]() { success = solver.calculate_transform(); } );

    OIIO_CHECK_ASSERT( success );

    // FullReport should be printed at this verbosity
    ASSERT_CONTAINS( output, "Solver Summary" );

    // Verify IDT matrix was calculated successfully
    const auto &IDT_matrix = solver.transform_matrix;
    OIIO_CHECK_EQUAL( IDT_matrix.size(), 3 );
    OIIO_CHECK_EQUAL( IDT_matrix[0].size(), 3 );
    OIIO_CHECK_EQUAL( IDT_matrix[1].size(), 3 );
    OIIO_CHECK_EQUAL( IDT_matrix[2].size(), 3 );

    // Verify matrix values are reasonable (not NaN, not infinite, rows sum appropriately)
    for ( int i = 0; i < 3; i++ )
    {
        double row_sum = IDT_matrix[i][0] + IDT_matrix[i][1] + IDT_matrix[i][2];
        // IDT matrix rows should sum to approximately 1.0 (with some tolerance)
        OIIO_CHECK_ASSERT( std::abs( row_sum - 1.0 ) < 0.1 );
    }
}

/// Tests that curve fitting returns false when optimization fails
void test_idt_curvefit_failure_returns_false()
{
    std::cout << std::endl
              << "test_idt_curvefit_failure_returns_false()" << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir = fixture.with_camera( "Blackmagic", "Cinema Camera" )
                         .with_illuminant( "D65" )
                         .build();

    // Set up solver with verbosity to capture summary output
    rta::core::SpectralSolver solver( { test_dir.get_database_path() } );
    solver.verbosity = 3;

    bool found_camera = solver.find_camera( "Blackmagic", "Cinema Camera" );
    OIIO_CHECK_ASSERT( found_camera );

    bool found_illum = solver.find_illuminant( "D65" );
    OIIO_CHECK_ASSERT( found_illum );

    bool observer_loaded = solver.load_spectral_data(
        test_dir.get_database_path() + "/cmf/cmf_1931.json", solver.observer );
    OIIO_CHECK_ASSERT( observer_loaded );

    bool training_loaded = solver.load_spectral_data(
        test_dir.get_database_path() + "/training/training_spectral.json",
        solver.training_data );
    OIIO_CHECK_ASSERT( training_loaded );

    solver.calculate_WB();

    // Inject NaN into camera data to force optimizer failure
    solver.camera["R"].values[0] = std::numeric_limits<double>::quiet_NaN();

    bool        success;
    std::string output =
        capture_stderr( [&]() { success = solver.calculate_transform(); } );

    // Optimization should fail and return false
    OIIO_CHECK_ASSERT( !success );
    // Summary should still be printed due to verbosity
    ASSERT_CONTAINS( output, "Solver Summary" );
}

/// Tests that external illuminant files with non-matching types are skipped
void test_illuminant_type_mismatch()
{
    std::cout << std::endl << "test_illuminant_type_mismatch()" << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir = fixture.with_camera( "Blackmagic", "Cinema Camera" )
                         .with_illuminant( "typeA" )
                         .with_illuminant( "typeB" )
                         .build();

    // Create a mock ImageSpec with camera metadata
    auto image_spec =
        ImageSpecBuilder().camera( "Blackmagic", "Cinema Camera" ).build();

    // Configure settings to request an illuminant type that doesn't match any files
    auto settings = SettingsBuilder()
                        .database( test_dir.get_database_path() )
                        .illuminant( "typeC" ) // Different from typeA and typeB
                        .build();

    std::vector<double> WB_multipliers;

    check_prepare_transform_spectral(
        image_spec,
        settings,
        WB_multipliers,
        false,
        "",
        "Failed to find illuminant type 'typec'",
        {} );
}

/// Tests that blackbody illuminant strings (e.g., "3200K") are correctly processed
void test_blackbody_illuminant_string()
{
    std::cout << std::endl << "test_blackbody_illuminant_string()" << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    // Test with valid blackbody CCT values that should trigger the blackbody branch
    int test_cases[] = { 2000, 2500, 3200, 3500 };

    for ( int test_case: test_cases )
    {
        std::filesystem::path output_path =
            std::filesystem::temp_directory_path() /
            ( "test_blackbody_" + std::to_string( test_case ) + ".exr" );

        // Build command
        auto args = CommandBuilder()
                        .illuminant( std::to_string( test_case ) + "K" )
                        .wb_method( "illuminant" )
                        .mat_method( "spectral" )
                        .input( dng_test_file )
                        .output( output_path.string() )
                        .build();

        // This should succeed and use the blackbody branch in find_illuminant
        std::string output =
            run_rawtoaces_with_data_dir( args, test_dir, false, false );

        // Verify no errors occurred
        ASSERT_NOT_CONTAINS( output, "Failed to find" );
        ASSERT_NOT_CONTAINS( output, "ERROR" );
        ASSERT_NOT_CONTAINS( output, "Failed to configure" );

        // Verify processing occurred
        ASSERT_CONTAINS( output, "Processing file" );
    }
}

/// Tests that auto-detection extracts white balance from RAW metadata when WB_multipliers is not provided
void test_auto_detect_illuminant_from_raw_metadata()
{
    std::cout << std::endl
              << "test_auto_detect_illuminant_from_raw_metadata()" << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    // Create a mock ImageSpec with camera metadata and raw:pre_mul attribute
    float pre_mul[4] = { 1.5f, 1.0f, 1.2f, 1.0f };
    auto  image_spec = ImageSpecBuilder()
                          .camera( "Blackmagic", "Cinema Camera" )
                          .raw_pre_mul( pre_mul, 4 )
                          .build();

    // Configure settings with empty illuminant (to trigger auto-detection)
    auto settings = SettingsBuilder()
                        .database( test_dir.get_database_path() )
                        .illuminant( "" ) // Empty to trigger auto-detection
                        .build();

    // Provide empty WB_multipliers to trigger extraction from raw:pre_mul
    std::vector<double>
        WB_multipliers; // Empty - will trigger raw:pre_mul extraction

    check_prepare_transform_spectral(
        image_spec,
        settings,
        WB_multipliers,
        true,
        "d60",
        "",
        { "Found illuminant: 'd60'." } );
}

/// Tests that auto-detection normalizes white balance multipliers when min_val > 0 and != 1
void test_auto_detect_illuminant_with_normalization()
{
    std::cout << std::endl
              << "test_auto_detect_illuminant_with_normalization()"
              << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    // Create a mock ImageSpec with camera metadata and raw:pre_mul attribute
    // Using values like {2.0, 1.5, 1.8, 1.5} where min=1.5, which is > 0 and != 1
    float pre_mul[4] = { 2.0f, 1.5f, 1.8f, 1.5f };
    auto  image_spec = ImageSpecBuilder()
                          .camera( "Blackmagic", "Cinema Camera" )
                          .raw_pre_mul( pre_mul, 4 )
                          .build();

    // Configure settings with empty illuminant (to trigger auto-detection)
    auto settings = SettingsBuilder()
                        .database( test_dir.get_database_path() )
                        .illuminant( "" ) // Empty to trigger auto-detection
                        .build();

    // Provide empty WB_multipliers to trigger extraction from raw:pre_mul
    std::vector<double>
        WB_multipliers; // Empty - will trigger raw:pre_mul extraction

    check_prepare_transform_spectral(
        image_spec,
        settings,
        WB_multipliers,
        true,
        "d55",
        "",
        { "Found illuminant: 'd55'." } );
}

/// Tests that auto-detection finds the illuminant the multipliers were
/// calculated for, including the warm ones, where red is the smallest.
void test_auto_detect_illuminant_round_trip()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();
    auto image_spec =
        ImageSpecBuilder().camera( "Blackmagic", "Cinema Camera" ).build();

    bool has_small_red = false;
    for ( const std::string illuminant:
          { "1500k", "2000k", "2500k", "3000k", "3500k", "d55", "d65" } )
    {
        std::vector<double>              multipliers;
        std::vector<std::vector<double>> matrix;
        std::string                      found_illuminant;
        std::string                      error_message;

        // Calculate the multipliers for a known illuminant.
        auto settings = SettingsBuilder()
                            .database( test_dir.get_database_path() )
                            .illuminant( illuminant )
                            .verbosity( 0 )
                            .build();
        settings.disable_cache = true;
        OIIO_CHECK_ASSERT( prepare_transform_spectral(
            image_spec,
            settings,
            multipliers,
            matrix,
            found_illuminant,
            error_message ) );
        OIIO_CHECK_EQUAL( multipliers.size(), 3 );
        has_small_red |= multipliers[0] < multipliers[1];

        // Find the illuminant from the multipliers.
        // Split green into two readings with the same mean. Both must
        // contribute to the green used to normalise the comparison.
        multipliers.push_back( multipliers[1] * 1.5 );
        multipliers[1] *= 0.5;
        settings.illuminant.clear();
        OIIO_CHECK_ASSERT( prepare_transform_spectral(
            image_spec,
            settings,
            multipliers,
            matrix,
            found_illuminant,
            error_message ) );
        OIIO_CHECK_EQUAL( found_illuminant, illuminant );
    }
    // Make sure the case in question is covered.
    OIIO_CHECK_ASSERT( has_small_red );
}

/// Tests that prepare_transform_spectral fails when IDT matrix calculation fails
void test_prepare_transform_spectral_idt_calculation_fail()
{
    std::cout << std::endl
              << "test_prepare_transform_spectral_idt_calculation_fail()"
              << std::endl;

    // Create test directory with database (no training - will create minimal one)
    TestFixture fixture;
    auto       &test_dir = fixture.with_camera( "Blackmagic", "Cinema Camera" )
                         .without_training()
                         .build();

    // Create training data with minimal structure that causes curve fitting to fail
    std::string training_dir = test_dir.get_database_path() + "/training";
    std::filesystem::create_directories( training_dir );
    std::string training_file = training_dir + "/training_spectral.json";

    // Create training data with only one patch and minimal wavelengths
    nlohmann::json training_json;
    training_json["units"] = "relative";
    training_json["index"] = { { "main", { "patch1" } } };

    nlohmann::json data_main;
    data_main["380"]              = { 0.1 };
    data_main["385"]              = { 0.1 };
    data_main["390"]              = { 0.1 };
    training_json["data"]["main"] = data_main;

    std::ofstream training_out( training_file );
    training_out << training_json.dump( 4 );
    training_out.close();

    // Create a mock ImageSpec with camera metadata
    auto image_spec =
        ImageSpecBuilder().camera( "Blackmagic", "Cinema Camera" ).build();

    // Configure settings with illuminant specified
    auto settings =
        SettingsBuilder().database( test_dir.get_database_path() ).build();

    // Provide WB_multipliers
    std::vector<double> WB_multipliers = { 1.5, 1.0, 1.2 };

    check_prepare_transform_spectral(
        image_spec,
        settings,
        WB_multipliers,
        false,
        "d65",
        "Failed to calculate IDT matrix from illuminant. "
        "Training data needs to be initialised prior to calling "
        "SpectralSolver::calculate_transform().",
        {} );
}

/// Tests that conversion succeeds when all required data is present
/// using a built-in illuminant (success case)
void test_spectral_conversion_builtin_illuminant_success()
{
    std::cout << std::endl
              << "test_spectral_conversion_builtin_illuminant_success()"
              << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    // Build command
    auto args = CommandBuilder()
                    .wb_method( "illuminant" )
                    .illuminant( "D65" )
                    .mat_method( "spectral" )
                    .input( dng_test_file )
                    .build();

    // This should succeed and create an output file
    std::string output =
        run_rawtoaces_with_data_dir( args, test_dir, false, false );

    assert_success_conversion( output );
}

/// Tests that conversion succeeds when all required data is present
/// using an illuminant file (success case)
void test_spectral_conversion_external_illuminant_success()
{
    std::cout << std::endl
              << "test_spectral_conversion_external_illuminant_success()"
              << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir = fixture.with_camera( "Blackmagic", "Cinema Camera" )
                         .with_illuminant( "test_illuminant" )
                         .build();

    // Build command
    auto args = CommandBuilder()
                    .wb_method( "illuminant" )
                    .illuminant( "test_illuminant" )
                    .mat_method( "spectral" )
                    .input( dng_test_file )
                    .build();

    // This should succeed and create an output file
    std::string output =
        run_rawtoaces_with_data_dir( args, test_dir, false, false );

    assert_success_conversion( output );
}

/// Tests that conversion succeeds when all required data is present,
/// using a legacy illuminant file using "header/illuminant" instead of
/// "header/type" (success case)
void test_spectral_conversion_external_legacy_illuminant_success()
{
    std::cout << std::endl
              << "test_spectral_conversion_external_legacy_illuminant_success()"
              << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" )
            .with_illuminant_custom( { { "schema_version", "0.1.0" },
                                       { "illuminant", "test_illuminant" } } )
            .build();

    // Build command
    auto args = CommandBuilder()
                    .wb_method( "illuminant" )
                    .illuminant( "test_illuminant" )
                    .mat_method( "spectral" )
                    .input( dng_test_file )
                    .build();

    // This should succeed and create an output file
    std::string output =
        run_rawtoaces_with_data_dir( args, test_dir, false, false );

    assert_success_conversion( output );
}

/// Tests complete rawtoaces application success case with spectral mode and all data present (should succeed)
void test_rawtoaces_spectral_mode_complete_success_with_custom_camera_info()
{
    std::cout
        << std::endl
        << "test_rawtoaces_spectral_mode_complete_success_with_custom_camera_info()"
        << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir = fixture.with_camera( "Canon", "EOS_R6" ).build();

    // Build command
    auto args = CommandBuilder()
                    .wb_method( "illuminant" )
                    .illuminant( "D65" )
                    .mat_method( "spectral" )
                    .custom_camera_make( "Canon" )
                    .custom_camera_model( "EOS_R6" )
                    .input( dng_test_file )
                    .build();

    // This should succeed with all data present
    std::string output = run_rawtoaces_with_data_dir( args, test_dir );

    assert_success_conversion( output );
}

/// Tests that conversion succeeds with default illuminant when none specified (should succeed)
void test_rawtoaces_spectral_mode_complete_success_with_default_illuminant_warning()
{
    std::cout
        << std::endl
        << "test_rawtoaces_spectral_mode_complete_success_with_default_illuminant_warning()"
        << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    // Build command (no --illuminant parameter)
    auto args = CommandBuilder()
                    .wb_method( "illuminant" )
                    .mat_method( "spectral" )
                    .input( dng_test_file )
                    .build();

    // This should succeed with default illuminant (D55)
    std::string output =
        run_rawtoaces_with_data_dir( args, test_dir, false, false );

    // Assert that default illuminant warning was shown
    ASSERT_CONTAINS(
        output,
        "Warning: the white balancing method was set to \"illuminant\", but no \"--illuminant\" parameter provided. D55 will be used as default." );
    assert_success_conversion( output );
}

/// Tests that illuminant parameter is ignored when using non-illuminant white balance method (should succeed)
void test_illuminant_ignored_with_metadata_wb()
{
    std::cout << std::endl
              << "test_illuminant_ignored_with_metadata_wb()" << std::endl;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    // Build command
    auto args = CommandBuilder()
                    .wb_method( "metadata" ) // Different from illuminant
                    .illuminant( "D65" )     // This should be ignored
                    .mat_method( "spectral" )
                    .input( dng_test_file )
                    .build();

    // This should succeed with metadata white balance (ignoring illuminant)
    std::string output =
        run_rawtoaces_with_data_dir( args, test_dir, false, false );

    // Assert that illuminant warning was shown
    ASSERT_CONTAINS(
        output,
        "Warning: the \"--illuminant\" parameter provided but the white balancing mode different from \"illuminant\" requested. The custom illuminant will be ignored." );

    // The illuminant must be detected from the multipliers, and the multipliers
    // must not be re-calculated for the provided illuminant.
    ASSERT_CONTAINS( output, "Found illuminant: '" );
    assert_success_conversion( output, false );
}

/// Tests that the illuminant setting has no effect on the result, unless the
/// illuminant white balancing method is selected.
void test_illuminant_setting_has_no_effect_with_metadata_wb()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    auto image_spec =
        ImageSpecBuilder().camera( "Blackmagic", "Cinema Camera" ).build();
    float cam_mul[4] = { 1.5f, 1.0f, 1.2f, 1.0f };
    image_spec.attribute(
        "raw:cam_mul", OIIO::TypeDesc( OIIO::TypeDesc::FLOAT, 4 ), cam_mul );

    std::vector<std::vector<double>> matrices[2];
    const std::string                illuminants[2] = { "", "2000K" };
    for ( size_t i = 0; i < 2; i++ )
    {
        ImageConverter converter;
        converter.settings = SettingsBuilder()
                                 .database( test_dir.get_database_path() )
                                 .wb_method( "metadata" )
                                 .illuminant( illuminants[i] )
                                 .mat_method( "spectral" )
                                 .build();

        OIIO::ParamValueList options;
        OIIO_CHECK_ASSERT( converter.configure( image_spec, options ) );
        OIIO_CHECK_EQUAL( options.get_string( "rta:FoundIlluminant" ), "d60" );
        OIIO_CHECK_EQUAL( converter.get_WB_multipliers().size(), 4 );
        matrices[i] = converter.get_transform_matrix();
    }
    OIIO_CHECK_ASSERT( matrices[0] == matrices[1] );
}

/// Tests prepare_transform_spectral when white balance calculation fails due to invalid illuminant data
void test_prepare_transform_spectral_wb_calculation_fail_due_to_invalid_illuminant_data()
{
    std::cout
        << std::endl
        << "test_prepare_transform_spectral_wb_calculation_fail_due_to_invalid_illuminant_data()"
        << std::endl;

    // Create test directory with database (with invalid illuminant)
    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" )
            .with_illuminant(
                "4200", nlohmann::json::array( { "power", "power2" } ) )
            .build(); // incorrect channel count

    // Build command
    auto args = CommandBuilder()
                    .wb_method( "illuminant" )
                    .illuminant( "4200" )
                    .mat_method( "spectral" )
                    .input( dng_test_file )
                    .build();

    // This should fail with error message about invalid illuminant data
    std::string output =
        run_rawtoaces_with_data_dir( args, test_dir, false, true );

    ASSERT_CONTAINS(
        output,
        "Reason: Failed to calculate white balance multipliers. "
        "Illuminant needs to be initialised prior to calling "
        "SpectralSolver::calculate_WB()." );
}

/// Tests prepare_transform_spectral when white balance calculation fails due to invalid camera data
void test_prepare_transform_spectral_wb_calculation_fail_due_to_invalid_camera_data()
{
    std::cout
        << std::endl
        << "test_prepare_transform_spectral_wb_calculation_fail_due_to_invalid_camera_data()"
        << std::endl;

    // Create test directory with database (with invalid camera)
    TestFixture fixture;
    auto       &test_dir = fixture
                         .with_camera(
                             "Blackmagic",
                             "Cinema Camera",
                             nlohmann::json::array( { "R", "G", "B", "D" } ) )
                         .with_illuminant( "4200" )
                         .build();

    // Build command
    auto args = CommandBuilder()
                    .wb_method( "illuminant" )
                    .illuminant( "4200" )
                    .mat_method( "spectral" )
                    .input( dng_test_file )
                    .build();

    // This should fail with error message about invalid camera data
    std::string output =
        run_rawtoaces_with_data_dir( args, test_dir, false, true );

    ASSERT_CONTAINS(
        output,
        "Reason: Failed to calculate white balance multipliers. "
        "Camera needs to be initialised prior to calling "
        "SpectralSolver::calculate_WB()." );
}

const std::string HELP_MESSAGE_SNIPPET =
    "Rawtoaces converts raw image files from a digital camera";

/// Tests that main returns 1 when invalid command-line arguments are provided
void test_main_parse_args_failure()
{
    std::cout << std::endl << "test_main_parse_args_failure()" << std::endl;

    // Test with invalid argument flag
    auto args =
        CommandBuilder().arg( "--invalid-flag-that-does-not-exist" ).build();

    // This should fail with exit code 1
    std::string output = run_rawtoaces_command( args, true );

    // Assert on expected error messages
    ASSERT_CONTAINS(
        output,
        "error: Invalid option \"--invalid-flag-that-does-not-exist\"" );
    ASSERT_CONTAINS( output, HELP_MESSAGE_SNIPPET );
}

/// Tests that main returns 1 when valid arguments are provided but parameters are invalid
void test_main_parse_parameters_failure()
{
    std::cout << std::endl
              << "test_main_parse_parameters_failure()" << std::endl;

    const std::map<std::string, std::string> tests = {
        { "--wb-method",
          "Error: Unsupported white balancing method: 'invalid'. The following methods are supported: metadata, illuminant, box, custom." },
        { "--mat-method",
          "Error: Unsupported matrix method: 'invalid'. The following methods are supported: auto, spectral, metadata, Adobe, custom." },
        { "--crop-mode",
          "Error: Unsupported cropping mode: 'invalid'. The following modes are supported: off, soft, hard." },
        { "--demosaic",
          "Error: Unsupported demosaicing algorithm: 'invalid'. The following algorithms are supported: " }
    };

    for ( const auto &[option, expected]: tests )
    {
        auto args = CommandBuilder().arg( option ).arg( "invalid" ).build();

        // This should fail with exit code 1 due to parse_parameters failure
        std::string output = run_rawtoaces_command( args, true );
        ASSERT_CONTAINS( output, expected );
    }
}

/// Tests that last_error_message is set when processing empty filename
void test_last_error_message_empty_filename()
{
    std::cout << std::endl
              << "test_last_error_message_empty_filename()" << std::endl;

    ImageConverter::Status status;
    std::string            error_message;
    bool                   result = check_input( "", status, error_message );

    OIIO_CHECK_ASSERT( !result );
    OIIO_CHECK_ASSERT( status == ImageConverter::Status::EmptyInputFilename );
    OIIO_CHECK_EQUAL( error_message, "Empty input filename provided." );
}

/// Tests that last_error_message is set when input file does not exist
void test_last_error_message_file_not_found()
{
    std::cout << std::endl
              << "test_last_error_message_file_not_found()" << std::endl;

    std::string            nonexistent_file = "nonexistent_file_12345.dng";
    ImageConverter::Status status;
    std::string            error_message;
    bool result = check_input( nonexistent_file, status, error_message );

    OIIO_CHECK_ASSERT( !result );
    OIIO_CHECK_ASSERT( status == ImageConverter::Status::InputFileNotFound );
    OIIO_CHECK_EQUAL( error_message.find( "Input file does not exist" ), 0 );
    OIIO_CHECK_EQUAL(
        error_message.find( nonexistent_file ) != std::string::npos, true );
}
/// Tests that last_error_message is set when output file already exists and overwrite is false
void test_last_error_message_file_exists()
{
    std::cout << std::endl
              << "test_last_error_message_file_exists()" << std::endl;

    if ( OIIO::openimageio_version() < 30000 )
        return;

    ImageConverter converter;
    converter.settings.overwrite = false;
    converter.settings.WB_method = ImageConverter::Settings::WBMethod::Metadata;
    converter.settings.matrix_method =
        ImageConverter::Settings::MatrixMethod::Metadata;

    std::string test_file = std::filesystem::absolute( dng_test_file ).string();

    // First we process the file successfully to create output
    bool first_result = converter.process_image( test_file );
    if ( !first_result )
    {
        return;
    }

    // Try to process again without overwrite - should fail with FileExists
    bool second_result = converter.process_image( test_file );
    OIIO_CHECK_ASSERT( !second_result );
    OIIO_CHECK_ASSERT( converter.status == ImageConverter::Status::FileExists );
    OIIO_CHECK_EQUAL(
        converter.last_error_message.find( "Output file already exists" ), 0 );
}

/// Tests that last_error_message persists after successful operations
void test_last_error_message_persists_after_success()
{
    std::cout << std::endl
              << "test_last_error_message_persists_after_success()"
              << std::endl;

    if ( OIIO::openimageio_version() < 30000 )
        return;

    ImageConverter converter;
    converter.settings.overwrite = true;
    converter.settings.WB_method = ImageConverter::Settings::WBMethod::Metadata;
    converter.settings.matrix_method =
        ImageConverter::Settings::MatrixMethod::Metadata;

    std::string test_file = std::filesystem::absolute( dng_test_file ).string();

    // First, cause an error
    converter.process_image( "nonexistent_file.dng" );
    OIIO_CHECK_ASSERT( !converter.last_error_message.empty() );
    std::string error_msg = converter.last_error_message;

    // Then, process successfully - error message should persist
    bool result = converter.process_image( test_file );
    OIIO_CHECK_ASSERT( result );
    OIIO_CHECK_ASSERT( converter.status == ImageConverter::Status::Success );
    // Error message should persist (not cleared on success)
    OIIO_CHECK_EQUAL( converter.last_error_message, error_msg );
}

/// Tests that last_error_message is set on configuration errors
void test_last_error_message_configure_error()
{
    std::cout << std::endl
              << "test_last_error_message_configure_error()" << std::endl;

    ImageConverter converter;
    std::string    nonexistent_file = "nonexistent_config_file.dng";

    OIIO::ParamValueList options;
    bool result = converter.configure( nonexistent_file, options );

    OIIO_CHECK_ASSERT( !result );
    OIIO_CHECK_ASSERT(
        converter.status == ImageConverter::Status::ConfigurationError );
    OIIO_CHECK_EQUAL(
        converter.last_error_message.find( "Failed to open image file" ), 0 );
}

/// Tests that last_error_message is set on output directory errors
void test_last_error_message_output_directory_error()
{
    std::cout << std::endl
              << "test_last_error_message_output_directory_error()"
              << std::endl;

    ImageConverter converter;
    converter.settings.create_dirs = false;
    converter.settings.output_dir =
        "/nonexistent/directory/path/that/does/not/exist";

    std::string test_file = std::filesystem::absolute( dng_test_file ).string();
    bool        result    = converter.process_image( test_file );

    OIIO_CHECK_ASSERT( !result );
    OIIO_CHECK_ASSERT(
        converter.status == ImageConverter::Status::OutputDirectoryError );
    ASSERT_NOT_CONTAINS(
        converter.last_error_message, "Failed to create directory: '" );
    ASSERT_CONTAINS(
        converter.last_error_message, converter.settings.output_dir );
}

/// Tests that errors from colour_transforms::fetch_illuminant_from_multipliers are relayed to last_error_message
void test_last_error_message_colour_transforms_illuminant_from_multipliers()
{
    std::cout
        << std::endl
        << "test_last_error_message_colour_transforms_illuminant_from_multipliers()"
        << std::endl;

    if ( OIIO::openimageio_version() < 30000 )
        return;

    // Create test directory with database
    TestFixture fixture;
    auto       &test_dir = fixture.build();

    ImageConverter converter;
    converter.settings.database_directories.clear();
    converter.settings.database_directories.push_back(
        test_dir.get_database_path() );
    converter.settings.WB_method = ImageConverter::Settings::WBMethod::Metadata;
    converter.settings.matrix_method =
        ImageConverter::Settings::MatrixMethod::Spectral;
    converter.settings.overwrite =
        true; // Avoid FileExists error from previous tests

    std::string test_file = std::filesystem::absolute( dng_test_file ).string();
    bool        result    = converter.process_image( test_file );

    OIIO_CHECK_ASSERT( !result );
    OIIO_CHECK_ASSERT(
        converter.status == ImageConverter::Status::ConfigurationError );
    // Error message should contain information about failing to find camera or illuminant
    OIIO_CHECK_ASSERT( !converter.last_error_message.empty() );
    // Check that error message is related to spectral/colour transform configuration
    bool has_relevant_error =
        converter.last_error_message.find( "Failed to find spectral data" ) !=
            std::string::npos ||
        converter.last_error_message.find( "Failed to find illuminant" ) !=
            std::string::npos ||
        converter.last_error_message.find( "Colour space transform" ) !=
            std::string::npos ||
        converter.last_error_message.find( "spectral" ) != std::string::npos;
    OIIO_CHECK_ASSERT( has_relevant_error );
}

/// Tests that errors from colour_transforms::fetch_matrix_from_illuminant are relayed to last_error_message
void test_last_error_message_colour_transforms_matrix_from_illuminant()
{
    std::cout
        << std::endl
        << "test_last_error_message_colour_transforms_matrix_from_illuminant()"
        << std::endl;

    if ( OIIO::openimageio_version() < 30000 )
        return;

    // Create test directory with camera but missing training data (will cause matrix calculation to fail)
    TestFixture fixture;
    auto       &test_dir = fixture.with_camera( "Blackmagic", "Cinema Camera" )
                         .without_training()
                         .with_illuminant( "D65" )
                         .build();

    ImageConverter converter;
    converter.settings.database_directories = { test_dir.get_database_path() };
    converter.settings.WB_method =
        ImageConverter::Settings::WBMethod::Illuminant;
    converter.settings.illuminant = "D65";
    converter.settings.matrix_method =
        ImageConverter::Settings::MatrixMethod::Spectral;
    converter.settings.overwrite = true;

    std::string test_file = std::filesystem::absolute( dng_test_file ).string();
    bool        result    = converter.process_image( test_file );

    // Should fail due to missing training data needed for IDT matrix calculation
    OIIO_CHECK_ASSERT( result == false );
    OIIO_CHECK_ASSERT(
        converter.status == ImageConverter::Status::ConfigurationError );
    OIIO_CHECK_ASSERT( !converter.last_error_message.empty() );
    // Error should be related to matrix/transform calculation
    bool has_relevant_error =
        converter.last_error_message.find( "Colour space transform" ) !=
            std::string::npos ||
        converter.last_error_message.find( "matrix" ) != std::string::npos ||
        converter.last_error_message.find( "Failed to calculate" ) !=
            std::string::npos ||
        converter.last_error_message.find( "spectral" ) != std::string::npos;
    OIIO_CHECK_ASSERT( has_relevant_error );
}

/// Tests that main prints help and returns 1 when no files are provided
void test_main_no_files_provided()
{
    std::cout << std::endl << "test_main_no_files_provided()" << std::endl;

    // Test with no files provided
    auto args = CommandBuilder().wb_method( "metadata" ).build();

    // This should fail with exit code 1 and print help
    std::string output = run_rawtoaces_command( args, true );

    ASSERT_CONTAINS( output, HELP_MESSAGE_SNIPPET );
}

/// Tests that main prints help when no files are processed
void test_main_no_files_processed()
{
    std::cout << std::endl << "test_main_no_files_processed()" << std::endl;

    // Create test directory with only filtered files (no valid RAW files)
    TestDirectory test_dir;
    test_dir.create_filtered_files_only();

    // Build command
    auto args = CommandBuilder()
                    .wb_method( "metadata" )
                    .input( test_dir.path() )
                    .build();

    // This should print help when no files are processed
    std::string output = run_rawtoaces_command( args, true );

    // Assert on expected output
    ASSERT_CONTAINS( output, HELP_MESSAGE_SNIPPET );
    ASSERT_NOT_CONTAINS( output, "Processing file" );
}

/// Tests that a file without the camera name can be configured when exiftool is
/// not available, unless the camera name is needed.
void test_configure_without_camera_name_and_exiftool()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    // Make a copy of the test image with the camera name removed, by replacing
    // the UniqueCameraModel tag (0xC614, of type 2) with an unknown one.
    std::ifstream     input( dng_test_file, std::ios::binary );
    std::stringstream stream;
    stream << input.rdbuf();
    std::string       data = stream.str();
    const std::string tag( "\xC6\x14\x00\x02", 4 );
    const size_t      pos = data.find( tag );
    OIIO_CHECK_ASSERT( pos != std::string::npos );
    if ( pos == std::string::npos )
        return;
    data.replace( pos, 2, "\xFF\xFF" );

    TestDirectory     test_dir;
    const std::string path =
        ( std::filesystem::path( test_dir.path() ) / "no_name.dng" ).string();
    std::ofstream( path, std::ios::binary ) << data;

    set_exiftool_path( false, false );

    ImageConverter converter;
    converter.settings.matrix_method =
        ImageConverter::Settings::MatrixMethod::Metadata;

    bool        result = false;
    std::string output = capture_stderr( [&]() {
        OIIO::ParamValueList options;
        result = converter.configure( path, options );
    } );
    OIIO_CHECK_ASSERT( result );
    OIIO_CHECK_ASSERT( converter.status == ImageConverter::Status::Success );
    OIIO_CHECK_EQUAL( converter.last_error_message, "" );
    ASSERT_CONTAINS( output, "Warning: Failed to fetch the metadata" );
    ASSERT_CONTAINS( output, "Exiftool not found" );

    converter.settings.matrix_method =
        ImageConverter::Settings::MatrixMethod::Spectral;
    OIIO::ParamValueList options;
    OIIO_CHECK_ASSERT( !converter.configure( path, options ) );
    OIIO_CHECK_ASSERT(
        converter.status == ImageConverter::Status::ConfigurationError );
    ASSERT_CONTAINS( converter.last_error_message, "Exiftool not found" );

    set_exiftool_path( true, true );
}

void test_fetch_missing_metadata()
{
    std::cout << std::endl << "test_fetch_missing_metadata()" << std::endl;

    set_exiftool_path( true, false );

    rta::util::ImageConverter converter;
    OIIO::ImageSpec           spec;
    std::string               error_message;

    converter.settings.disable_exiftool = true;
    bool result                         = fetch_missing_metadata(
        dng_test_file, converter.settings, spec, error_message );
    OIIO_CHECK_ASSERT( result );
    OIIO_CHECK_EQUAL( spec.get_string_attribute( "cameraMake" ), "" );
    OIIO_CHECK_EQUAL( spec.get_string_attribute( "cameraModel" ), "" );

    converter.settings.disable_exiftool = false;
    converter.settings.lens_correction_types =
        rta::util::ImageConverter::Settings::LensCorrectionType::Vignetting;
    result = fetch_missing_metadata(
        nef_test_file, converter.settings, spec, error_message );
    OIIO_CHECK_ASSERT( result );
    OIIO_CHECK_EQUAL(
        spec.get_string_attribute( "cameraMake" ), "NIKON CORPORATION" );
    OIIO_CHECK_EQUAL(
        spec.get_string_attribute( "cameraModel" ), "NIKON D200" );

#if ( RTA_ENABLE_LENSFUN )
    OIIO_CHECK_EQUAL(
        spec.get_string_attribute( "lensModel" ),
        "AF Zoom-Nikkor 28-70mm f/3.5-4.5D" );
    OIIO_CHECK_EQUAL( spec.get_float_attribute( "aperture" ), 8.0f );
    OIIO_CHECK_EQUAL( spec.get_float_attribute( "focalLength" ), 28.0f );
#endif // ( RTA_ENABLE_LENSFUN )

    spec.extra_attribs.remove( "cameraMake" );
    spec.extra_attribs.remove( "cameraModel" );
    // The dng doesn't contain these attributes, but the call should not fail.
    result = fetch_missing_metadata(
        dng_test_file, converter.settings, spec, error_message );
    OIIO_CHECK_ASSERT( result );

    // The camera name is only required by the methods which use spectral data.
    using Settings = ImageConverter::Settings;
    const std::vector<
        std::tuple<Settings::WBMethod, Settings::MatrixMethod, bool>>
        methods = { { Settings::WBMethod::Metadata,
                      Settings::MatrixMethod::Auto,
                      true },
                    { Settings::WBMethod::Metadata,
                      Settings::MatrixMethod::Metadata,
                      true },
                    { Settings::WBMethod::Metadata,
                      Settings::MatrixMethod::Adobe,
                      true },
                    { Settings::WBMethod::Custom,
                      Settings::MatrixMethod::Custom,
                      true },
                    { Settings::WBMethod::Metadata,
                      Settings::MatrixMethod::Spectral,
                      false },
                    { Settings::WBMethod::Illuminant,
                      Settings::MatrixMethod::Metadata,
                      false } };
    for ( const auto &[WB_method, matrix_method, expected_result]: methods )
    {
        converter.settings.WB_method     = WB_method;
        converter.settings.matrix_method = matrix_method;
        spec.extra_attribs.remove( "cameraMake" );
        spec.extra_attribs.remove( "cameraModel" );
        error_message.clear();
        result = fetch_missing_metadata(
            "wrong_filename", converter.settings, spec, error_message );
        OIIO_CHECK_EQUAL( result, expected_result );
        // The reason must be available in both cases.
        OIIO_CHECK_ASSERT( !error_message.empty() );
    }

    // A mandatory lens correction needs the camera name as well.
    converter.settings.WB_method     = Settings::WBMethod::Metadata;
    converter.settings.matrix_method = Settings::MatrixMethod::Metadata;
    for ( bool is_required: { false, true } )
    {
        converter.settings.require_lens_correction = is_required;
        spec.extra_attribs.remove( "cameraMake" );
        spec.extra_attribs.remove( "cameraModel" );
        result = fetch_missing_metadata(
            "wrong_filename", converter.settings, spec, error_message );
        OIIO_CHECK_EQUAL( result, !is_required );
    }
    converter.settings.require_lens_correction = false;
    converter.settings.WB_method               = Settings::WBMethod::Metadata;
    converter.settings.matrix_method           = Settings::MatrixMethod::Auto;

#if ( RTA_ENABLE_LENSFUN )
    spec["cameraMake"]  = "some camera make";
    spec["cameraModel"] = "some camera model";
    converter.settings.lens_correction_types =
        rta::util::ImageConverter::Settings::LensCorrectionType::Vignetting;
    converter.settings.require_lens_correction = false;
    result                                     = fetch_missing_metadata(
        "wrong_filename", converter.settings, spec, error_message );
    OIIO_CHECK_ASSERT( result );
#endif // ( RTA_ENABLE_LENSFUN )
}

/// Tests that main prints FileExists hint when output file already exists
void test_main_file_exists_hint()
{
    std::cout << std::endl << "test_main_file_exists_hint()" << std::endl;

    if ( OIIO::openimageio_version() < 30000 )
        return;

    std::string test_file = std::filesystem::absolute( dng_test_file ).string();

    // First process the file successfully to create output
    auto args1 = CommandBuilder()
                     .wb_method( "metadata" )
                     .mat_method( "metadata" )
                     .input( test_file )
                     .build();
    std::string output1 = run_rawtoaces_command( args1, true );

    // Try to process again without overwrite - should fail and show hint
    auto args2 = CommandBuilder()
                     .wb_method( "metadata" )
                     .mat_method( "metadata" )
                     .without_overwrite()
                     .input( test_file )
                     .build();
    std::string output2 = run_rawtoaces_command( args2, true );

    // Assert on expected error message and hint
    ASSERT_CONTAINS( output2, "Failed on file" );
    ASSERT_CONTAINS( output2, "Reason:" );
    ASSERT_CONTAINS(
        output2, "Hint: Use --overwrite to allow overwriting existing files." );
}

/// Tests that main prints OutputDirectoryError hint when output directory doesn't exist
void test_main_output_directory_error_hint()
{
    std::cout << std::endl
              << "test_main_output_directory_error_hint()" << std::endl;

    if ( OIIO::openimageio_version() < 30000 )
        return;

    std::string test_file = std::filesystem::absolute( dng_test_file ).string();

    // Try to process with non-existent output directory and create_dirs disabled
    auto args =
        CommandBuilder()
            .wb_method( "metadata" )
            .mat_method( "metadata" )
            .output_dir( "/nonexistent/directory/path/that/does/not/exist" )
            .without_create_dirs()
            .input( test_file )
            .build();
    std::string output = run_rawtoaces_command( args, true );

    // Assert on expected error message and hint
    ASSERT_CONTAINS( output, "Failed on file" );
    ASSERT_CONTAINS( output, "Reason:" );
    ASSERT_CONTAINS(
        output, "Hint: Use --create-dirs to create missing directories." );
}

/// Tests that main prints error message without hint for file not found errors
void test_main_error_message_without_hint()
{
    std::cout << std::endl
              << "test_main_error_message_without_hint()" << std::endl;

    // Test with non-existent file - error happens during file collection
    auto args = CommandBuilder()
                    .wb_method( "metadata" )
                    .input( "nonexistent_file_12345.dng" )
                    .build();
    std::string output = run_rawtoaces_command( args, true );

    // Assert on expected error message - file not found during collection
    ASSERT_CONTAINS( output, "File or directory not found" );
    ASSERT_NOT_CONTAINS( output, "Hint: Use --overwrite" );
    ASSERT_NOT_CONTAINS( output, "Hint: Use --create-dirs" );
}

void check_data_dir_hint( const std::vector<std::string> &args )
{
    // Test with missing database
    std::string output = run_rawtoaces_command( args, true );

    // Assert on expected error message - file not found during collection
    ASSERT_CONTAINS( output, "Spectral measurements database not found" );
    ASSERT_CONTAINS( output, "--data-dir parameter" );
}

void test_main_error_data_dir_hint()
{
    std::cout << '\n' << __FUNCTION__ << std::endl;

    std::string test_file = std::filesystem::absolute( nef_test_file ).string();

    auto args =
        CommandBuilder().mat_method( "spectral" ).input( test_file ).build();
    std::string output = run_rawtoaces_command( args, true );

    check_data_dir_hint( args );
    check_data_dir_hint( { "--list-cameras" } );
    check_data_dir_hint( { "--list-illuminants" } );
}

/// Tests bit-wise operations on LensCorrectionType
void test_lens_correction_type()
{
    std::cout << "\n" << __FUNCTION__ << std::endl;

    rta::util::ImageConverter::Settings::LensCorrectionType types =
        rta::util::ImageConverter::Settings::LensCorrectionType::Distortion;
    OIIO_CHECK_ASSERT(
        types ==
        rta::util::ImageConverter::Settings::LensCorrectionType::Distortion );

    types |=
        rta::util::ImageConverter::Settings::LensCorrectionType::Vignetting;
    OIIO_CHECK_ASSERT(
        ( types & rta::util::ImageConverter::Settings::LensCorrectionType::
                      Vignetting ) !=
        rta::util::ImageConverter::Settings::LensCorrectionType::None );
    OIIO_CHECK_ASSERT(
        ( types & rta::util::ImageConverter::Settings::LensCorrectionType::
                      Distortion ) !=
        rta::util::ImageConverter::Settings::LensCorrectionType::None );
    OIIO_CHECK_ASSERT(
        ( types & rta::util::ImageConverter::Settings::LensCorrectionType::
                      Aberration ) ==
        rta::util::ImageConverter::Settings::LensCorrectionType::None );

    OIIO_CHECK_ASSERT(
        types &&
        rta::util::ImageConverter::Settings::LensCorrectionType::Vignetting );
    OIIO_CHECK_ASSERT(
        types &&
        rta::util::ImageConverter::Settings::LensCorrectionType::Distortion );
    OIIO_CHECK_ASSERT( !(
        types &&
        rta::util::ImageConverter::Settings::LensCorrectionType::Aberration ) );
}

/// The correction must be passed to LibRaw if any of the two factors is set.
void test_chromatic_aberration_being_set()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    const float factors[][2] = {
        { 1.0f, 1.0f }, { 1.01f, 1.0f }, { 1.0f, 0.99f }, { 1.01f, 0.99f }
    };

    for ( const auto &factor: factors )
    {
        ImageConverter converter;
        converter.settings.matrix_method =
            ImageConverter::Settings::MatrixMethod::Metadata;
        converter.settings.chromatic_aberration[0] = factor[0];
        converter.settings.chromatic_aberration[1] = factor[1];

        OIIO::ImageSpec      spec;
        OIIO::ParamValueList options;
        OIIO_CHECK_ASSERT( converter.configure( spec, options ) );

        const auto aber = options.find(
            "raw:aber", OIIO::TypeDesc( OIIO::TypeDesc::FLOAT, 2 ) );
        bool is_set   = aber != options.end();
        bool expected = factor[0] != 1.0f || factor[1] != 1.0f;
        OIIO_CHECK_EQUAL( is_set, expected );
        if ( is_set )
        {
            OIIO_CHECK_EQUAL( aber->get_float_indexed( 0 ), factor[0] );
            OIIO_CHECK_EQUAL( aber->get_float_indexed( 1 ), factor[1] );
        }
    }
}

/// Illuminant white balance solves three RGB multipliers and passes four
/// values to LibRaw, repeating the first green.
void test_illuminant_wb_sets_raw_user_mul()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    auto image_spec =
        ImageSpecBuilder().camera( "Blackmagic", "Cinema Camera" ).build();
    auto settings = SettingsBuilder()
                        .database( test_dir.get_database_path() )
                        .wb_method( "illuminant" )
                        .illuminant( "D65" )
                        .mat_method( "spectral" )
                        .build();

    ImageConverter converter;
    converter.settings               = settings;
    converter.settings.disable_cache = true;

    OIIO::ParamValueList options;
    bool                 success = converter.configure( image_spec, options );
    OIIO_CHECK_ASSERT( success );

    const auto &solved = converter.get_WB_multipliers();
    OIIO_CHECK_EQUAL( solved.size(), 3 );

    const auto user_mul = options.find(
        "raw:user_mul", OIIO::TypeDesc( OIIO::TypeDesc::FLOAT, 4 ) );
    OIIO_CHECK_ASSERT( user_mul != options.end() );
    OIIO_CHECK_EQUAL_THRESH(
        user_mul->get_float_indexed( 0 ),
        static_cast<float>( solved[0] ),
        1e-5f );
    OIIO_CHECK_EQUAL_THRESH(
        user_mul->get_float_indexed( 1 ),
        static_cast<float>( solved[1] ),
        1e-5f );
    OIIO_CHECK_EQUAL_THRESH(
        user_mul->get_float_indexed( 2 ),
        static_cast<float>( solved[2] ),
        1e-5f );
    // Second green repeats the first when the solve only produced RGB.
    OIIO_CHECK_EQUAL_THRESH(
        user_mul->get_float_indexed( 3 ),
        static_cast<float>( solved[1] ),
        1e-5f );
}

/// Auto-detected illuminant white balance does not invent multipliers, so
/// LibRaw is not given a raw:user_mul hint.
void test_illuminant_wb_without_solved_multipliers_skips_user_mul()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    float pre_mul[4] = { 1.5f, 1.0f, 1.2f, 1.0f };
    auto  image_spec = ImageSpecBuilder()
                          .camera( "Blackmagic", "Cinema Camera" )
                          .raw_pre_mul( pre_mul, 4 )
                          .build();
    auto settings = SettingsBuilder()
                        .database( test_dir.get_database_path() )
                        .wb_method( "illuminant" )
                        .illuminant( "" )
                        .mat_method( "spectral" )
                        .build();

    ImageConverter converter;
    converter.settings               = settings;
    converter.settings.disable_cache = true;

    OIIO::ParamValueList options;
    bool                 success = converter.configure( image_spec, options );
    OIIO_CHECK_ASSERT( success );
    OIIO_CHECK_EQUAL( converter.get_WB_multipliers().size(), 0 );
    OIIO_CHECK_ASSERT(
        options.find(
            "raw:user_mul", OIIO::TypeDesc( OIIO::TypeDesc::FLOAT, 4 ) ) ==
        options.end() );
}

/// The DNG metadata matrix must be available with every white balancing
/// method, including the ones which don't provide 4 multipliers.
void test_DNG_metadata_matrix_with_all_wb_methods()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    // OpenImageIO 2.x does not provide the DNG attributes, so set them here to
    // be able to run this test with all versions.
    const float cam_mul[4]      = { 1.58983f, 1.0f, 1.26518f, 0.0f };
    const float color_matrix1[] = { 1.31197f, -0.49679f, 0.01156f, -0.41723f,
                                    1.44237f, 0.04528f,  0.06723f, 0.2171f,
                                    0.72651f, 0.0f,      0.0f,     0.0f };
    const float color_matrix2[] = { 1.00885f, -0.27351f, -0.08258f, -0.48997f,
                                    1.34441f, 0.11174f,  -0.06406f, 0.32997f,
                                    0.53917f, 0.0f,      0.0f,      0.0f };
    const float calibration[16] = { 1, 0, 0, 0, 0, 1, 0, 0,
                                    0, 0, 1, 0, 0, 0, 0, 0 };
    const auto  float4          = OIIO::TypeDesc( OIIO::TypeDesc::FLOAT, 4 );
    const auto  float12         = OIIO::TypeDesc( OIIO::TypeDesc::FLOAT, 12 );
    const auto  float16         = OIIO::TypeDesc( OIIO::TypeDesc::FLOAT, 16 );

    auto spec = ImageSpecBuilder()
                    .camera( "Blackmagic", "Cinema Camera" )
                    .raw_pre_mul( cam_mul, 4 )
                    .build();
    spec.attribute( "raw:cam_mul", float4, cam_mul );
    spec.attribute( "raw:dng:version", 16908288 );
    spec.attribute( "raw:dng:baseline_exposure", 2.4f );
    spec.attribute( "raw:dng:calibration_illuminant1", 17 );
    spec.attribute( "raw:dng:calibration_illuminant2", 21 );
    spec.attribute( "raw:dng:color_matrix1", float12, color_matrix1 );
    spec.attribute( "raw:dng:color_matrix2", float12, color_matrix2 );
    spec.attribute( "raw:dng:camera_calibration1", float16, calibration );
    spec.attribute( "raw:dng:camera_calibration2", float16, calibration );

    // White-balanced greys must stay neutral.
    auto check_matrix = []( const ImageConverter &converter ) {
        const auto &matrix = converter.get_transform_matrix();
        OIIO_CHECK_EQUAL( matrix.size(), 3 );
        double grey[3];
        for ( size_t i = 0; i < 3; i++ )
            grey[i] = matrix[i][0] + matrix[i][1] + matrix[i][2];
        OIIO_CHECK_ASSERT( grey[1] > 0.0 );
        OIIO_CHECK_EQUAL_THRESH( grey[0] / grey[1], 1.0, 1e-4 );
        OIIO_CHECK_EQUAL_THRESH( grey[2] / grey[1], 1.0, 1e-4 );
    };

    for ( const std::string wb_method:
          { "metadata", "illuminant", "box", "custom" } )
    {
        ImageConverter converter;
        converter.settings = SettingsBuilder()
                                 .database( test_dir.get_database_path() )
                                 .wb_method( wb_method )
                                 .illuminant( "D55" )
                                 .build();
        converter.settings.matrix_method =
            ImageConverter::Settings::MatrixMethod::Metadata;
        converter.settings.custom_camera_make  = "Blackmagic";
        converter.settings.custom_camera_model = "Cinema Camera";
        converter.settings.disable_exiftool    = true;

        OIIO::ParamValueList spec_options;
        OIIO_CHECK_ASSERT( converter.configure( spec, spec_options ) );
        check_matrix( converter );

        // The same with the attributes coming from an image file.
        OIIO::ParamValueList file_options;
        OIIO_CHECK_ASSERT( converter.configure( dng_test_file, file_options ) );
        if ( OIIO::openimageio_version() >= 30000 )
            check_matrix( converter );
    }
}

void test_metadata_wb_being_set()
{
    // Set the WB multipliers in the image spec, as if they came from an
    // image file.
    float           wb[4] = { 2.0f, 1.0f, 1.5f, 1.2f };
    OIIO::ImageSpec spec;
    spec.extra_attribs.attribute(
        "raw:cam_mul", OIIO::TypeDesc( OIIO::TypeDesc::FLOAT, 4 ), wb );

    rta::util::ImageConverter converter;
    converter.settings.WB_method =
        rta::util::ImageConverter::Settings::WBMethod::Metadata;

    OIIO::ParamValueList hints;
    bool                 success        = converter.configure( spec, hints );
    const auto          &wb_multipliers = converter.get_WB_multipliers();

    OIIO_CHECK_ASSERT( success );
    OIIO_CHECK_EQUAL( wb_multipliers.size(), 4 );
    OIIO_CHECK_EQUAL_THRESH( wb_multipliers[0], 2.0f, 1e-5 );
    OIIO_CHECK_EQUAL_THRESH( wb_multipliers[1], 1.0f, 1e-5 );
    OIIO_CHECK_EQUAL_THRESH( wb_multipliers[2], 1.5f, 1e-5 );
    OIIO_CHECK_EQUAL_THRESH( wb_multipliers[3], 1.2f, 1e-5 );
}

/// The multipliers of one image must not be used for the next one.
void test_wb_is_reset_between_images()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    float           wb[4] = { 3.0f, 1.0f, 1.2f, 1.0f };
    OIIO::ImageSpec spec_with_wb;
    spec_with_wb.attribute(
        "raw:cam_mul", OIIO::TypeDesc( OIIO::TypeDesc::FLOAT, 4 ), wb );
    OIIO::ImageSpec spec_without_wb;

    ImageConverter converter;
    converter.settings.matrix_method =
        ImageConverter::Settings::MatrixMethod::Metadata;

    OIIO::ParamValueList hints1;
    OIIO_CHECK_ASSERT( converter.configure( spec_with_wb, hints1 ) );
    OIIO_CHECK_EQUAL( converter.get_WB_multipliers().size(), 4 );

    // No multipliers in the file.
    OIIO::ParamValueList hints2;
    OIIO_CHECK_ASSERT( converter.configure( spec_without_wb, hints2 ) );
    OIIO_CHECK_EQUAL( converter.get_WB_multipliers().size(), 0 );

    // The multipliers are present, but not used.
    OIIO_CHECK_ASSERT( converter.configure( spec_with_wb, hints1 ) );
    converter.settings.WB_method = ImageConverter::Settings::WBMethod::Box;
    OIIO::ParamValueList hints3;
    OIIO_CHECK_ASSERT( converter.configure( spec_with_wb, hints3 ) );
    OIIO_CHECK_EQUAL( converter.get_WB_multipliers().size(), 0 );
}

void test_custom_wb_being_set()
{
    rta::util::ImageConverter converter;
    converter.settings.WB_method =
        rta::util::ImageConverter::Settings::WBMethod::Custom;
    converter.settings.custom_WB[0] = 2.0f;
    converter.settings.custom_WB[1] = 1.0f;
    converter.settings.custom_WB[2] = 1.5f;
    converter.settings.custom_WB[3] = 1.2f;

    OIIO::ImageSpec      spec;
    OIIO::ParamValueList hints;
    bool                 success        = converter.configure( spec, hints );
    const auto          &wb_multipliers = converter.get_WB_multipliers();

    OIIO_CHECK_ASSERT( success );
    OIIO_CHECK_EQUAL( wb_multipliers.size(), 4 );
    OIIO_CHECK_EQUAL_THRESH( wb_multipliers[0], 2.0f, 1e-5 );
    OIIO_CHECK_EQUAL_THRESH( wb_multipliers[1], 1.0f, 1e-5 );
    OIIO_CHECK_EQUAL_THRESH( wb_multipliers[2], 1.5f, 1e-5 );
    OIIO_CHECK_EQUAL_THRESH( wb_multipliers[3], 1.2f, 1e-5 );
}

/// LibRaw only uses the ratio of the multipliers, so scaling all of them must
/// not change the DNG matrix, and with it the exposure.
void test_DNG_metadata_matrix_ignores_wb_scale()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    // The smallest multiplier is green in the first set, and red in the second.
    const float multipliers[2][4] = { { 2.0f, 1.0f, 1.5f, 1.0f },
                                      { 0.8f, 1.0f, 2.5f, 1.0f } };

    for ( const auto &set: multipliers )
    {
        std::vector<std::vector<double>> expected;
        for ( float scale: { 1.0f, 2.0f, 0.5f } )
        {
            ImageConverter converter;
            converter.settings.WB_method =
                ImageConverter::Settings::WBMethod::Custom;
            converter.settings.matrix_method =
                ImageConverter::Settings::MatrixMethod::Metadata;
            converter.settings.disable_exiftool = true;
            for ( size_t i = 0; i < 4; i++ )
                converter.settings.custom_WB[i] = set[i] * scale;

            OIIO::ParamValueList options;
            OIIO_CHECK_ASSERT( converter.configure( dng_test_file, options ) );

            const auto &matrix = converter.get_transform_matrix();
            OIIO_CHECK_EQUAL( matrix.size(), 3 );
            if ( expected.empty() )
                expected = matrix;
            for ( size_t i = 0; i < 3; i++ )
                for ( size_t j = 0; j < 3; j++ )
                    OIIO_CHECK_EQUAL_THRESH(
                        matrix[i][j], expected[i][j], 1e-5 );
        }
    }
}

void test_save_image_compression_warning()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    if ( OIIO::openimageio_version() < 30000 )
        return;

    ImageConverter converter;
    converter.settings.overwrite   = true;
    converter.settings.compression = "zip";

    std::string test_file = std::filesystem::absolute( dng_test_file ).string();

    bool result;
    auto output = capture_stderr(
        [&]() { result = converter.process_image( test_file ); } );

    OIIO_CHECK_ASSERT( result );
    ASSERT_CONTAINS(
        output,
        "Warning: The ST2065-4 standard does not allow compressed files" );
}

void test_save_image_type_warning()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    rta::util::ImageConverter converter;
    OIIO::ImageBuf            buffer;
    converter.load_image( nef_test_file, {}, buffer );

    std::filesystem::path output_path =
        std::filesystem::temp_directory_path() / "test_float.exr";

    bool result;
    auto output = capture_stderr( [&]() {
        result = converter.save_image(
            output_path.string(), buffer, OIIO::TypeDesc::FLOAT );
    } );

    OIIO_ASSERT( result );
    ASSERT_CONTAINS(
        output,
        "The ST2065-4 standard requires the pixel values to be 16-bit floating "
        "point." );
}

void test_load_image_types()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    std::vector<OIIO::TypeDesc> data_types = { OIIO::TypeDesc::FLOAT,
                                               OIIO::TypeDesc::UINT16,
                                               OIIO::TypeDesc::NONE };

    for ( auto data_type: data_types )
    {
        rta::util::ImageConverter converter;
        OIIO::ImageBuf            buffer;

        bool result =
            converter.load_image( nef_test_file, {}, buffer, data_type );

        if ( data_type != OIIO::TypeDesc::NONE )
        {
            OIIO_ASSERT( result );
            OIIO_CHECK_EQUAL( buffer.spec().width, 3899 );
            OIIO_CHECK_EQUAL( buffer.spec().height, 2616 );
            OIIO_CHECK_EQUAL( buffer.spec().format, data_type );
        }
        else
        {
            OIIO_ASSERT( !result );
        }
    }
}

/// The white balance multipliers must be present in the output file, both for
/// the methods which provide 3 values, and the ones which provide 4.
void test_applied_white_balance_is_saved()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    if ( OIIO::openimageio_version() < 30000 )
        return;

    TestDirectory test_dir;
    TestFixture   fixture;
    auto         &database_dir =
        fixture.with_camera( "Blackmagic", "Cinema Camera" ).build();

    for ( const std::string wb_method: { "custom", "illuminant" } )
    {
        ImageConverter converter;
        converter.settings = SettingsBuilder()
                                 .database( database_dir.get_database_path() )
                                 .wb_method( wb_method )
                                 .illuminant( "D55" )
                                 .mat_method( "custom" )
                                 .build();
        converter.settings.custom_WB[0]               = 2.0f;
        converter.settings.custom_WB[2]               = 1.5f;
        converter.settings.custom_camera_make         = "Blackmagic";
        converter.settings.custom_camera_model        = "Cinema Camera";
        converter.settings.disable_exiftool           = true;
        converter.settings.keep_diagnostic_attributes = true;

        std::string path = ( std::filesystem::path( test_dir.path() ) /
                             ( wb_method + ".exr" ) )
                               .string();

        OIIO::ParamValueList options;
        OIIO::ImageBuf       buffer;
        OIIO_CHECK_ASSERT( converter.configure( dng_test_file, options ) );
        OIIO_CHECK_ASSERT(
            converter.load_image( dng_test_file, options, buffer ) );
        OIIO_CHECK_ASSERT( converter.save_image( path, buffer ) );

        const auto &expected = converter.get_WB_multipliers();
        OIIO_CHECK_EQUAL( expected.size(), wb_method == "custom" ? 4 : 3 );

        auto input = OIIO::ImageInput::open( path );
        OIIO_CHECK_ASSERT( input );
        const auto attribute =
            input->spec().find_attribute( "rta:AppliedWhiteBalance" );
        OIIO_CHECK_ASSERT( attribute != nullptr );
        if ( attribute != nullptr )
        {
            OIIO_CHECK_EQUAL(
                attribute->type().basetype, OIIO::TypeDesc::FLOAT );
            OIIO_CHECK_EQUAL( attribute->type().basevalues(), expected.size() );
            const float *values =
                static_cast<const float *>( attribute->data() );
            for ( size_t i = 0; i < expected.size(); i++ )
                OIIO_CHECK_EQUAL_THRESH(
                    values[i], static_cast<float>( expected[i] ), 1e-5f );
        }
        input->close();
    }
}

void test_timing_wrapper()
{
    rta::util::ImageConverter converter;
    converter.settings.verbosity  = 1;
    converter.settings.use_timing = true;

    OIIO::ImageSpec spec( 64, 64, 3, OIIO::TypeDesc::FLOAT );
    OIIO::ImageBuf  buffer( "NAME", spec );

    bool result;
    auto output = capture_stderr(
        [&]() { result = converter.apply_scale( buffer, buffer ); } );

    OIIO_ASSERT( result );
    ASSERT_CONTAINS( output, "Applying scale" );
    ASSERT_CONTAINS( output, "Timing: NAME/applying scale" );
}

/// Tests that apply_matrix cannot be executed twice on the same image.
/// The first application succeeds and marks the destination image buffer with
/// the `rta:AppliedColourTransformMatrix` attribute. A second application that
/// uses the already-processed image as its source must fail.
void test_apply_matrix_twice()
{
    std::cout << "\n" << __FUNCTION__ << std::endl;

    OIIO::ImageSpec spec( 4, 4, 3, OIIO::TypeDesc::FLOAT );
    OIIO::ImageBuf  src( "src", spec );
    OIIO::ImageBuf  dst( "dst", spec );

    // Simple identity 3x3 matrix.
    std::vector<std::vector<double>> matrix = { { 1.0, 0.0, 0.0 },
                                                { 0.0, 1.0, 0.0 },
                                                { 0.0, 0.0, 1.0 } };

    std::string error_message;

    // First application should succeed and mark the destination image.
    bool result = apply_matrix( matrix, dst, src, error_message );
    OIIO_CHECK_ASSERT( result );
    OIIO_CHECK_EQUAL( error_message, "" );
    OIIO_CHECK_ASSERT(
        dst.spec().find_attribute( "rta:AppliedColourTransformMatrix" ) !=
        nullptr );

    // A second application using the already-processed image as source should
    // fail because the colour transform matrix has already been applied.
    OIIO::ImageBuf dst2( "dst2", spec );
    error_message.clear();
    result = apply_matrix( matrix, dst2, dst, error_message );
    OIIO_CHECK_ASSERT( !result );
    ASSERT_CONTAINS(
        error_message, "Colour transform matrix has already been applied." );
}

/// Tests that apply_crop cannot be executed twice on the same image.
/// The first application succeeds and marks the destination image buffer with
/// the `rta:AppliedCrop` attribute. A second application that uses the
/// already-cropped image as its source must fail.
void test_apply_crop_twice()
{
    std::cout << "\n" << __FUNCTION__ << std::endl;

    ImageConverter converter;
    converter.settings.crop_mode = ImageConverter::Settings::CropMode::Off;

    OIIO::ImageSpec spec( 4, 4, 3, OIIO::TypeDesc::FLOAT );
    OIIO::ImageBuf  src( "src", spec );
    OIIO::ImageBuf  dst( "dst", spec );

    // First application should succeed and mark the destination image.
    bool result = converter.apply_crop( dst, src );
    OIIO_CHECK_ASSERT( result );
    OIIO_CHECK_EQUAL(
        dst.spec().get_string_attribute( "rta:AppliedCrop" ), "Off" );

    // A second application using the already-cropped image as source should
    // fail because the crop has already been applied.
    OIIO::ImageBuf dst2( "dst2", spec );
    result = converter.apply_crop( dst2, dst );
    OIIO_CHECK_ASSERT( !result );
    ASSERT_CONTAINS(
        converter.last_error_message, "Crop has already been applied." );
}

/// Tests that apply_scale cannot be executed twice on the same image.
/// The first application succeeds and marks the destination image buffer with
/// the `rta:AppliedScale` attribute. A second application that uses the
/// already-scaled image as its source must fail.
void test_apply_scale_twice()
{
    std::cout << "\n" << __FUNCTION__ << std::endl;

    ImageConverter converter;

    OIIO::ImageSpec spec( 4, 4, 3, OIIO::TypeDesc::FLOAT );
    OIIO::ImageBuf  src( "src", spec );
    OIIO::ImageBuf  dst( "dst", spec );

    // First application should succeed and mark the destination image.
    bool result = converter.apply_scale( dst, src );
    OIIO_CHECK_ASSERT( result );
    OIIO_CHECK_ASSERT(
        dst.spec().find_attribute( "rta:AppliedScale" ) != nullptr );

    // A second application using the already-scaled image as source should
    // fail because the scale has already been applied.
    OIIO::ImageBuf dst2( "dst2", spec );
    result = converter.apply_scale( dst2, dst );
    OIIO_CHECK_ASSERT( !result );
    ASSERT_CONTAINS(
        converter.last_error_message, "Scale has already been applied." );
}

/// Tests that remove_diagnostic_attributes removes the diagnostic
/// attributes from an ImageSpec.
/// The attributes rta:AppliedLensVignetteCorrection,
/// rta:AppliedLensDistortionCorrection,
/// rta:AppliedLensChromaticAberrationCorrection,
/// rta:AppliedColourTransformMatrix, rta:AppliedCrop, and
/// rta:AppliedScale are all removed.
void test_remove_diagnostic_attributes()
{
    std::cout << "\n" << __FUNCTION__ << std::endl;

    OIIO::ImageSpec spec( 4, 4, 3, OIIO::TypeDesc::FLOAT );

    // Add all diagnostic attributes to the spec.
    spec["rta:FoundIlluminant"]                          = "d55";
    spec["rta:AppliedWhiteBalance"]                      = 1;
    spec["rta:AppliedLensVignetteCorrection"]            = 1;
    spec["rta:AppliedLensDistortionCorrection"]          = 1;
    spec["rta:AppliedLensChromaticAberrationCorrection"] = 1;
    spec["rta:AppliedColourTransformMatrix"]             = 1;
    spec["rta:AppliedCrop"]                              = "Off";
    spec["rta:AppliedScale"]                             = 2.0f;

    // Verify all attributes are present before removal.
    OIIO_CHECK_ASSERT(
        spec.find_attribute( "rta:FoundIlluminant" ) != nullptr );
    OIIO_CHECK_ASSERT(
        spec.find_attribute( "rta:AppliedWhiteBalance" ) != nullptr );
    OIIO_CHECK_ASSERT(
        spec.find_attribute( "rta:AppliedLensVignetteCorrection" ) != nullptr );
    OIIO_CHECK_ASSERT(
        spec.find_attribute( "rta:AppliedLensDistortionCorrection" ) !=
        nullptr );
    OIIO_CHECK_ASSERT(
        spec.find_attribute( "rta:AppliedLensChromaticAberrationCorrection" ) !=
        nullptr );
    OIIO_CHECK_ASSERT(
        spec.find_attribute( "rta:AppliedColourTransformMatrix" ) != nullptr );
    OIIO_CHECK_ASSERT( spec.find_attribute( "rta:AppliedCrop" ) != nullptr );
    OIIO_CHECK_ASSERT( spec.find_attribute( "rta:AppliedScale" ) != nullptr );

    // Remove diagnostic attributes.
    remove_diagnostic_attributes( spec );

    // Verify all diagnostic attributes are removed.
    OIIO_CHECK_ASSERT(
        spec.find_attribute( "rta:FoundIlluminant" ) == nullptr );
    OIIO_CHECK_ASSERT(
        spec.find_attribute( "rta:AppliedWhiteBalance" ) == nullptr );
    OIIO_CHECK_ASSERT(
        spec.find_attribute( "rta:AppliedLensVignetteCorrection" ) == nullptr );
    OIIO_CHECK_ASSERT(
        spec.find_attribute( "rta:AppliedLensDistortionCorrection" ) ==
        nullptr );
    OIIO_CHECK_ASSERT(
        spec.find_attribute( "rta:AppliedLensChromaticAberrationCorrection" ) ==
        nullptr );
    OIIO_CHECK_ASSERT(
        spec.find_attribute( "rta:AppliedColourTransformMatrix" ) == nullptr );
    OIIO_CHECK_ASSERT( spec.find_attribute( "rta:AppliedCrop" ) == nullptr );

    // AppliedScale is also removed by remove_diagnostic_attributes.
    OIIO_CHECK_ASSERT( spec.find_attribute( "rta:AppliedScale" ) == nullptr );
}

/// Tests that save_image removes diagnostic attributes from the output
/// ImageSpec when keep_diagnostic_attributes is false (the default).
/// An ImageBuf with diagnostic attributes is saved to an EXR file, which is
/// then read back to confirm the rta:* attributes are not present.
void test_save_image_removes_diagnostic_attributes()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    if ( OIIO::openimageio_version() < 30000 )
        return;

    ImageConverter converter;
    converter.settings.overwrite = true;

    // Create a buffer with all diagnostic attributes set.
    OIIO::ImageSpec spec( 4, 4, 3, OIIO::TypeDesc::FLOAT );
    OIIO::ImageBuf  buf( "test", spec );
    buf.specmod()["rta:AppliedLensVignetteCorrection"]            = 1;
    buf.specmod()["rta:AppliedLensDistortionCorrection"]          = 1;
    buf.specmod()["rta:AppliedLensChromaticAberrationCorrection"] = 1;
    buf.specmod()["rta:AppliedColourTransformMatrix"]             = 1;
    buf.specmod()["rta:AppliedCrop"]                              = "Off";
    buf.specmod()["rta:AppliedScale"]                             = 2.0f;
    buf.specmod()["rta:AppliedWhiteBalance"]                      = 1.0f;
    buf.specmod()["rta:FoundIlluminant"]                          = "D65";

    // Verify all attributes are present before saving.
    OIIO_CHECK_ASSERT(
        buf.spec().find_attribute( "rta:AppliedLensVignetteCorrection" ) !=
        nullptr );
    OIIO_CHECK_ASSERT(
        buf.spec().find_attribute( "rta:AppliedLensDistortionCorrection" ) !=
        nullptr );
    OIIO_CHECK_ASSERT(
        buf.spec().find_attribute(
            "rta:AppliedLensChromaticAberrationCorrection" ) != nullptr );
    OIIO_CHECK_ASSERT(
        buf.spec().find_attribute( "rta:AppliedColourTransformMatrix" ) !=
        nullptr );
    OIIO_CHECK_ASSERT(
        buf.spec().find_attribute( "rta:AppliedCrop" ) != nullptr );
    OIIO_CHECK_ASSERT(
        buf.spec().find_attribute( "rta:AppliedScale" ) != nullptr );
    OIIO_CHECK_ASSERT(
        buf.spec().find_attribute( "rta:AppliedWhiteBalance" ) != nullptr );
    OIIO_CHECK_ASSERT(
        buf.spec().find_attribute( "rta:FoundIlluminant" ) != nullptr );

    std::filesystem::path output_path =
        std::filesystem::temp_directory_path() /
        "test_save_image_removes_diagnostic_attributes.exr";

    bool result = converter.save_image(
        output_path.string(), buf, OIIO::TypeDesc::FLOAT );
    OIIO_CHECK_ASSERT( result );

    // Read back the output file and verify diagnostic attributes are removed.
    auto input = OIIO::ImageInput::open( output_path.string() );
    OIIO_CHECK_ASSERT( input );
    OIIO::ImageSpec read_spec = input->spec();

    OIIO_CHECK_ASSERT(
        read_spec.find_attribute( "rta:AppliedLensVignetteCorrection" ) ==
        nullptr );
    OIIO_CHECK_ASSERT(
        read_spec.find_attribute( "rta:AppliedLensDistortionCorrection" ) ==
        nullptr );
    OIIO_CHECK_ASSERT(
        read_spec.find_attribute(
            "rta:AppliedLensChromaticAberrationCorrection" ) == nullptr );
    OIIO_CHECK_ASSERT(
        read_spec.find_attribute( "rta:AppliedColourTransformMatrix" ) ==
        nullptr );
    OIIO_CHECK_ASSERT(
        read_spec.find_attribute( "rta:AppliedCrop" ) == nullptr );
    OIIO_CHECK_ASSERT(
        read_spec.find_attribute( "rta:AppliedScale" ) == nullptr );
    OIIO_CHECK_ASSERT(
        read_spec.find_attribute( "rta:AppliedWhiteBalance" ) == nullptr );
    OIIO_CHECK_ASSERT(
        read_spec.find_attribute( "rta:FoundIlluminant" ) == nullptr );

    input->close();
    std::filesystem::remove( output_path );
}

/// Tests that save_image keeps diagnostic attributes in the output when
/// keep_diagnostic_attributes is set to true.
/// An ImageBuf with diagnostic attributes is saved to an EXR file, which is
/// then read back to confirm the rta:* attributes are preserved.
void test_save_image_keeps_diagnostic_attributes()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    if ( OIIO::openimageio_version() < 30000 )
        return;

    ImageConverter converter;
    converter.settings.overwrite                  = true;
    converter.settings.keep_diagnostic_attributes = true;

    // Create a buffer with all diagnostic attributes set.
    OIIO::ImageSpec spec( 4, 4, 3, OIIO::TypeDesc::FLOAT );
    OIIO::ImageBuf  buf( "test", spec );
    buf.specmod()["rta:AppliedLensVignetteCorrection"]            = 1;
    buf.specmod()["rta:AppliedLensDistortionCorrection"]          = 1;
    buf.specmod()["rta:AppliedLensChromaticAberrationCorrection"] = 1;
    buf.specmod()["rta:AppliedColourTransformMatrix"]             = 1;
    buf.specmod()["rta:AppliedCrop"]                              = "Off";
    buf.specmod()["rta:AppliedScale"]                             = 2.0f;
    buf.specmod()["rta:AppliedWhiteBalance"]                      = 1.0f;
    buf.specmod()["rta:FoundIlluminant"]                          = "D65";

    // Verify all attributes are present before saving.
    OIIO_CHECK_ASSERT(
        buf.spec().find_attribute( "rta:AppliedLensVignetteCorrection" ) !=
        nullptr );
    OIIO_CHECK_ASSERT(
        buf.spec().find_attribute( "rta:AppliedLensDistortionCorrection" ) !=
        nullptr );
    OIIO_CHECK_ASSERT(
        buf.spec().find_attribute(
            "rta:AppliedLensChromaticAberrationCorrection" ) != nullptr );
    OIIO_CHECK_ASSERT(
        buf.spec().find_attribute( "rta:AppliedColourTransformMatrix" ) !=
        nullptr );
    OIIO_CHECK_ASSERT(
        buf.spec().find_attribute( "rta:AppliedCrop" ) != nullptr );
    OIIO_CHECK_ASSERT(
        buf.spec().find_attribute( "rta:AppliedScale" ) != nullptr );
    OIIO_CHECK_ASSERT(
        buf.spec().find_attribute( "rta:AppliedWhiteBalance" ) != nullptr );
    OIIO_CHECK_ASSERT(
        buf.spec().find_attribute( "rta:FoundIlluminant" ) != nullptr );

    std::filesystem::path output_path =
        std::filesystem::temp_directory_path() /
        "test_save_image_keeps_diagnostic_attributes.exr";

    bool result = converter.save_image(
        output_path.string(), buf, OIIO::TypeDesc::FLOAT );
    OIIO_CHECK_ASSERT( result );

    // Read back the output file and verify diagnostic attributes are kept.
    auto input = OIIO::ImageInput::open( output_path.string() );
    OIIO_CHECK_ASSERT( input );
    OIIO::ImageSpec read_spec = input->spec();

    OIIO_CHECK_ASSERT(
        read_spec.find_attribute( "rta:AppliedLensVignetteCorrection" ) !=
        nullptr );
    OIIO_CHECK_ASSERT(
        read_spec.find_attribute( "rta:AppliedLensDistortionCorrection" ) !=
        nullptr );
    OIIO_CHECK_ASSERT(
        read_spec.find_attribute(
            "rta:AppliedLensChromaticAberrationCorrection" ) != nullptr );
    OIIO_CHECK_ASSERT(
        read_spec.find_attribute( "rta:AppliedColourTransformMatrix" ) !=
        nullptr );
    OIIO_CHECK_ASSERT(
        read_spec.find_attribute( "rta:AppliedCrop" ) != nullptr );
    OIIO_CHECK_ASSERT(
        read_spec.find_attribute( "rta:AppliedScale" ) != nullptr );
    OIIO_CHECK_ASSERT(
        read_spec.find_attribute( "rta:AppliedWhiteBalance" ) != nullptr );
    OIIO_CHECK_ASSERT(
        read_spec.find_attribute( "rta:FoundIlluminant" ) != nullptr );

    input->close();
    std::filesystem::remove( output_path );
}

int main( int, char ** )
{
    try
    {
        // Tests for collect_image_files
        test_collect_image_files_directory();
        test_collect_image_files_single_file();
        test_collect_image_files_nonexistent_path();
        test_collect_image_files_empty_directory();
        test_collect_image_files_directory_with_only_filtered_files();
        test_collect_image_files_multiple_paths();
        test_collect_image_files_mixed_valid_invalid_paths();

        // Tests for raw extensions
        test_parse_raw_extensions();

        // Tests for database_paths
        test_database_paths_default();
        test_database_paths_rawtoaces_env();
        test_database_paths_ampas_env();
        test_database_paths_both_env();
        test_database_paths_override_path();

        // Tests for utility functions
        test_convert_linux_path_to_windows_path();
        test_empty_input_path();

        // Tests for fix_metadata
        test_fix_metadata_all_attributes();
        test_fix_metadata_destination_exists();
        test_fix_metadata_source_missing();
        test_fix_metadata_source_missing();

        test_fetch_missing_metadata();
        test_configure_without_camera_name_and_exiftool();

        test_combine_make_model();
        test_empty_aliases();
        test_collect_aliases();
        test_get_supported_cameras( false );
        test_get_supported_cameras( true );
        test_find_camera_alias();
        test_find_camera_skips_invalid_files();

        // Tests for parse_parameters
        test_parse_parameters_list_formats();
        test_parse_parameters_list_cameras();
        test_parse_parameters_list_cameras( true );
        test_parse_parameters_list_illuminants();
        test_parse_parameters_list_illuminants( true );
        test_parse_parameters_lens_correction();

        // Tests for prepare_transform_spectral parts
        test_missing_camera_manufacturer();
        test_empty_camera_model();
        test_camera_data_not_found();

        test_fallback_to_metadata();
        test_missing_training_data();
        test_missing_observer_data();
        test_missing_illuminant_data();
        test_illuminant_type_not_found();
        test_invalid_daylight_cct_exits();
        test_invalid_blackbody_cct_exits();
        test_auto_detect_illuminant_with_wb_multipliers();
        test_database_location_not_directory_warning();
        test_database_location_missing_warning();
        test_load_spectral_data_absolute_path();
        test_illuminant_file_load_failure();
        test_illuminant_type_mismatch();
        test_all_illuminants_skips_invalid_files();
        test_find_illuminant_camera_no_main_key();
        test_find_illuminant_camera_wrong_size();
        test_blackbody_illuminant_string();

        test_idt_verbosity_level_1();
        test_idt_verbosity_level_2();
        test_idt_verbosity_level_3();
        test_auto_detect_illuminant_from_raw_metadata();
        test_auto_detect_illuminant_with_normalization();
        test_auto_detect_illuminant_round_trip();
        test_idt_curvefit_failure_returns_false();

        test_spectral_conversion_builtin_illuminant_success();
        test_spectral_conversion_external_illuminant_success();
        test_spectral_conversion_external_legacy_illuminant_success();

        test_rawtoaces_spectral_mode_complete_success_with_custom_camera_info();

        test_prepare_transform_spectral_wb_calculation_fail_due_to_invalid_illuminant_data();
        test_prepare_transform_spectral_wb_calculation_fail_due_to_invalid_camera_data();
        test_prepare_transform_spectral_idt_calculation_fail();

        test_rawtoaces_spectral_mode_complete_success_with_default_illuminant_warning();
        test_illuminant_ignored_with_metadata_wb();
        test_illuminant_setting_has_no_effect_with_metadata_wb();

        // Tests for last_error_message functionality
        test_last_error_message_empty_filename();
        test_last_error_message_file_not_found();
        test_last_error_message_file_exists();
        test_last_error_message_persists_after_success();
        test_last_error_message_configure_error();
        test_last_error_message_output_directory_error();
        test_last_error_message_colour_transforms_illuminant_from_multipliers();
        test_last_error_message_colour_transforms_matrix_from_illuminant();

        // Tests for main.cpp error paths
        test_main_parse_args_failure();
        test_main_parse_parameters_failure();
        test_main_no_files_provided();
        test_main_no_files_processed();
        test_main_file_exists_hint();
        test_main_output_directory_error_hint();
        test_main_error_message_without_hint();
        test_main_error_data_dir_hint();

        test_illuminant_wb_sets_raw_user_mul();
        test_illuminant_wb_without_solved_multipliers_skips_user_mul();
        test_DNG_metadata_matrix_with_all_wb_methods();
        test_metadata_wb_being_set();
        test_wb_is_reset_between_images();
        test_custom_wb_being_set();
        test_DNG_metadata_matrix_ignores_wb_scale();

        // Tests for lens correction types
        test_lens_correction_type();
        test_chromatic_aberration_being_set();

        // Test compression warning.
        test_save_image_compression_warning();
        test_save_image_type_warning();

        test_load_image_types();
        test_applied_white_balance_is_saved();

        test_timing_wrapper();
        test_apply_matrix_twice();
        test_apply_crop_twice();
        test_apply_scale_twice();
        test_remove_diagnostic_attributes();
        test_save_image_removes_diagnostic_attributes();
        test_save_image_keeps_diagnostic_attributes();
    }
    catch ( const std::exception &e )
    {
        std::cerr << "Exception caught in main: " << e.what() << std::endl;
    }
    catch ( ... )
    {
        std::cerr << "Unknown exception caught in main" << std::endl;
    }

    return unit_test_failures;
}
