// SPDX-License-Identifier: Apache-2.0
// Copyright Contributors to the rawtoaces Project.

#ifdef WIN32
#    define WIN32_LEAN_AND_MEAN
#    include <windows.h>
#endif

#include "test_utils.h"
#include <OpenImageIO/unittest.h>

#include "../src/cpp/rawtoaces_util/colour_transforms.h"
#include <rawtoaces/rawtoaces_core.h>

namespace
{
const std::vector<double> k_wb_multipliers = { 1.5, 1.0, 1.2 };
} // namespace

/// Verifies cache hit/miss logging for illuminant lookup by WB multipliers.
void test_fetch_illuminant_from_multipliers_cache_hit()
{
    std::cout << std::endl
              << "test_fetch_illuminant_from_multipliers_cache_hit()"
              << std::endl;

    TestFixture fixture;
    auto &test_dir = fixture.with_camera( "CacheBrand", "CacheModel" ).build();

    rta::core::SpectralSolver solver( { test_dir.get_database_path() } );

    std::string illuminant;
    std::string error_message;

    std::string output = capture_stderr( [&]() {
        bool success = rta::util::fetch_illuminant_from_multipliers(
            "CacheBrand",
            "CacheModel",
            k_wb_multipliers,
            solver,
            1,
            false,
            illuminant,
            error_message );
        OIIO_CHECK_ASSERT( success );

        success = rta::util::fetch_illuminant_from_multipliers(
            "CacheBrand",
            "CacheModel",
            k_wb_multipliers,
            solver,
            1,
            false,
            illuminant,
            error_message );
        OIIO_CHECK_ASSERT( success );
    } );

    ASSERT_CONTAINS(
        output,
        "Cache (illuminant from WB): not found. Calculating a new entry." );
    ASSERT_CONTAINS( output, "Cache (illuminant from WB): found in cache!" );
}

/// Ensures invalid camera spectral data causes illuminant auto-detect failure.
void test_fetch_illuminant_from_multipliers_invalid_camera_data()
{
    std::cout << std::endl
              << "test_fetch_illuminant_from_multipliers_invalid_camera_data()"
              << std::endl;

    TestFixture fixture;
    auto       &test_dir = fixture
                         .with_camera(
                             "InvalidCamera",
                             "BadData",
                             nlohmann::json::array( { "R", "G", "B", "D" } ) )
                         .build();

    rta::core::SpectralSolver solver( { test_dir.get_database_path() } );

    std::string illuminant;
    std::string error_message;

    bool success = rta::util::fetch_illuminant_from_multipliers(
        "InvalidCamera",
        "BadData",
        k_wb_multipliers,
        solver,
        1,
        false,
        illuminant,
        error_message );

    OIIO_CHECK_ASSERT( !success );
    ASSERT_CONTAINS(
        error_message,
        "Failed to find illuminant from white balance multipliers." );
}

/// Ensures malformed illuminant files are skipped by the auto-detection.
void test_fetch_illuminant_from_multipliers_invalid_illuminant_file()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "Canon", "EOS_R6_bad_illuminant" )
            .with_illuminant( "Bad", nlohmann::json::array( { "not_power" } ) )
            .build();

    rta::core::SpectralSolver solver( { test_dir.get_database_path() } );
    solver.verbosity = 1;

    std::string illuminant;
    std::string error_message;
    bool        success = false;

    auto output = capture_stderr( [&]() {
        success = rta::util::fetch_illuminant_from_multipliers(
            "Canon",
            "EOS_R6_bad_illuminant",
            k_wb_multipliers,
            solver,
            0,
            true,
            illuminant,
            error_message );
    } );

    OIIO_CHECK_ASSERT( success );
    OIIO_CHECK_NE( illuminant, "Bad" );
    ASSERT_CONTAINS( output, "Warning: Skipping the illuminant file" );
}

/// Ensures cache-disable flag bypasses cache hits for illuminant lookup.
void test_fetch_illuminant_from_multipliers_cache_disabled()
{
    std::cout << std::endl
              << "test_fetch_illuminant_from_multipliers_cache_disabled()"
              << std::endl;

    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "NoCacheBrand", "NoCacheModel" ).build();

    rta::core::SpectralSolver solver( { test_dir.get_database_path() } );

    std::string illuminant;
    std::string error_message;

    std::string output = capture_stderr( [&]() {
        bool success = rta::util::fetch_illuminant_from_multipliers(
            "NoCacheBrand",
            "NoCacheModel",
            k_wb_multipliers,
            solver,
            1,
            true,
            illuminant,
            error_message );
        OIIO_CHECK_ASSERT( success );

        success = rta::util::fetch_illuminant_from_multipliers(
            "NoCacheBrand",
            "NoCacheModel",
            k_wb_multipliers,
            solver,
            1,
            true,
            illuminant,
            error_message );
        OIIO_CHECK_ASSERT( success );
    } );

    ASSERT_CONTAINS( output, "Cache (illuminant from WB): disabled." );
    ASSERT_NOT_CONTAINS(
        output, "Cache (illuminant from WB): found in cache!" );
}

/// Verifies WB multipliers calculation and cache hit for illuminant lookup.
void test_fetch_multipliers_from_illuminant_cache_hit()
{
    std::cout << std::endl
              << "test_fetch_multipliers_from_illuminant_cache_hit()"
              << std::endl;

    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "CacheBrand2", "CacheModel2" ).build();

    rta::core::SpectralSolver solver( { test_dir.get_database_path() } );

    std::vector<double> wb_multipliers;
    std::string         error_message;
    std::string         output = capture_stderr( [&]() {
        bool success = rta::util::fetch_multipliers_from_illuminant(
            "CacheBrand2",
            "CacheModel2",
            "D65",
            solver,
            1,
            false,
            wb_multipliers,
            error_message );
        OIIO_CHECK_ASSERT( success );
        OIIO_CHECK_EQUAL( wb_multipliers.size(), 3 );

        success = rta::util::fetch_multipliers_from_illuminant(
            "CacheBrand2",
            "CacheModel2",
            "D65",
            solver,
            1,
            false,
            wb_multipliers,
            error_message );
        OIIO_CHECK_ASSERT( success );
    } );

    rta::core::SpectralSolver solver_expected(
        { test_dir.get_database_path() } );
    OIIO_CHECK_ASSERT(
        solver_expected.find_camera( "CacheBrand2", "CacheModel2" ) );
    OIIO_CHECK_ASSERT( solver_expected.find_illuminant( "D65" ) );
    OIIO_CHECK_ASSERT( solver_expected.calculate_WB() );

    const auto &expected = solver_expected.get_WB_multipliers();
    OIIO_CHECK_EQUAL( expected.size(), 3 );
    for ( size_t i = 0; i < 3; i++ )
    {
        OIIO_CHECK_EQUAL_THRESH( wb_multipliers[i], expected[i], 1e-7 );
    }

    ASSERT_CONTAINS(
        output,
        "Cache (WB from illuminant): not found. Calculating a new entry." );
    ASSERT_CONTAINS( output, "Cache (WB from illuminant): found in cache!" );
    ASSERT_CONTAINS( output, "White balance coefficients:" );
}

/// Ensures WB multipliers are cleared and error is logged on failure.
void test_fetch_multipliers_from_illuminant_failure_clears_output()
{
    std::cout
        << std::endl
        << "test_fetch_multipliers_from_illuminant_failure_clears_output()"
        << std::endl;

    TestFixture fixture;
    auto       &test_dir = fixture
                         .with_camera(
                             "BadWB",
                             "BadWBModel",
                             nlohmann::json::array( { "R", "G", "B", "D" } ) )
                         .with_illuminant( "4200" )
                         .build();

    rta::core::SpectralSolver solver( { test_dir.get_database_path() } );

    std::vector<double> wb_multipliers = { 9.0, 9.0, 9.0 };
    std::string         error_message;

    bool        success;
    std::string output = capture_stderr( [&]() {
        success = rta::util::fetch_multipliers_from_illuminant(
            "BadWB",
            "BadWBModel",
            "4200",
            solver,
            1,
            false,
            wb_multipliers,
            error_message );
    } );

    OIIO_CHECK_ASSERT( !success );
    OIIO_CHECK_EQUAL( wb_multipliers.size(), 0 );
    ASSERT_CONTAINS(
        error_message, "Failed to calculate white balance multipliers" );
}

/// Verifies IDT matrix calculation and cache hit for illuminant lookup.
void test_fetch_matrix_from_illuminant_cache_hit()
{
    std::cout << std::endl
              << "test_fetch_matrix_from_illuminant_cache_hit()" << std::endl;

    TestFixture fixture;
    auto       &test_dir =
        fixture.with_camera( "CacheBrand3", "CacheModel3" ).build();

    rta::core::SpectralSolver solver( { test_dir.get_database_path() } );

    std::vector<std::vector<double>> matrix;
    std::string                      error_message;
    std::string                      output = capture_stderr( [&]() {
        bool success = rta::util::fetch_matrix_from_illuminant(
            "CacheBrand3",
            "CacheModel3",
            "D65",
            solver,
            1,
            false,
            matrix,
            error_message );
        OIIO_CHECK_ASSERT( success );

        success = rta::util::fetch_matrix_from_illuminant(
            "CacheBrand3",
            "CacheModel3",
            "D65",
            solver,
            1,
            false,
            matrix,
            error_message );
        OIIO_CHECK_ASSERT( success );
    } );

    rta::core::SpectralSolver solver_expected(
        { test_dir.get_database_path() } );
    OIIO_CHECK_ASSERT(
        solver_expected.find_camera( "CacheBrand3", "CacheModel3" ) );
    OIIO_CHECK_ASSERT( solver_expected.load_spectral_data(
        "training/training_spectral.json", solver_expected.training_data ) );
    OIIO_CHECK_ASSERT( solver_expected.load_spectral_data(
        "cmf/cmf_1931.json", solver_expected.observer ) );
    OIIO_CHECK_ASSERT( solver_expected.find_illuminant( "D65" ) );
    OIIO_CHECK_ASSERT( solver_expected.calculate_WB() );
    OIIO_CHECK_ASSERT( solver_expected.calculate_transform() );

    const auto &expected = solver_expected.transform_matrix;
    OIIO_CHECK_EQUAL( matrix.size(), 3 );
    OIIO_CHECK_EQUAL( matrix[0].size(), 3 );
    for ( size_t row = 0; row < 3; row++ )
    {
        for ( size_t col = 0; col < 3; col++ )
        {
            OIIO_CHECK_EQUAL_THRESH(
                matrix[row][col], expected[row][col], 1e-7 );
        }
    }

    ASSERT_CONTAINS(
        output,
        "Cache (matrix from illuminant): not found. Calculating a new entry." );
    ASSERT_CONTAINS(
        output, "Cache (matrix from illuminant): found in cache!" );
    ASSERT_CONTAINS( output, "Input Device Transform (IDT) matrix:" );
}

/// Verifies DNG-metadata IDT matrix values and cache hit behavior.
void test_fetch_matrix_from_metadata_cache_hit_and_values()
{
    std::cout << std::endl
              << "test_fetch_matrix_from_metadata_cache_hit_and_values()"
              << std::endl;

    rta::core::Metadata metadata;
    init_metadata( metadata );

    std::vector<std::vector<double>> matrix;
    bool                             success1;
    bool                             success2;
    std::string                      error_message1;
    std::string                      error_message2;
    std::string                      output = capture_stderr( [&]() {
        success1 = rta::util::fetch_matrix_from_metadata(
            metadata, 1, false, matrix, error_message1 );
        success2 = rta::util::fetch_matrix_from_metadata(
            metadata, 1, false, matrix, error_message2 );
    } );

    OIIO_CHECK_ASSERT( success1 );
    OIIO_CHECK_ASSERT( success2 );
    OIIO_CHECK_ASSERT( error_message1.empty() );
    OIIO_CHECK_ASSERT( error_message2.empty() );
    OIIO_CHECK_EQUAL( matrix.size(), 3 );
    OIIO_CHECK_EQUAL( matrix[0].size(), 3 );
    ASSERT_CONTAINS(
        output,
        "Cache (matrix from DNG metadata): not found. Calculating a new entry." );
    ASSERT_CONTAINS(
        output, "Cache (matrix from DNG metadata): found in cache!" );
    ASSERT_CONTAINS( output, "Input Device Transform (IDT) matrix:" );

    rta::core::MetadataSolver solver( metadata );
    bool                      success = solver.calculate_transform();
    OIIO_CHECK_ASSERT( success );

    auto &expected = solver.transform_matrix;
    for ( size_t row = 0; row < 3; row++ )
    {
        for ( size_t col = 0; col < 3; col++ )
        {
            OIIO_CHECK_EQUAL_THRESH(
                matrix[row][col], expected[row][col], 1e-7 );
        }
    }
}

void test_fetch_matrix_from_metadata_failure_clears_output()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    std::vector<double> non_invertible_mat = { 1, 0, 0, 1, 0, 0, 1, 0, 0 };

    rta::core::Metadata metadata;
    init_metadata( metadata );
    metadata.calibration[0].XYZ_to_RGB_matrix = non_invertible_mat;
    metadata.calibration[1].XYZ_to_RGB_matrix = non_invertible_mat;

    std::vector<std::vector<double>> matrix;
    bool                             success;
    std::string                      error_message;
    std::string                      output = capture_stderr( [&]() {
        success = rta::util::fetch_matrix_from_metadata(
            metadata, 1, false, matrix, error_message );
    } );

    OIIO_CHECK_ASSERT( !success );
    OIIO_CHECK_EQUAL(
        error_message,
        "Failed to calculate transform matrix from DNG metadata. Failed to "
        "find a suitable illuminant." );
    OIIO_CHECK_EQUAL( matrix.size(), 0 );
}

/// Ensures missing camera data fails during illuminant-from-WB.
void test_fetch_illuminant_from_multipliers_missing_camera()
{
    std::cout << std::endl
              << "test_fetch_illuminant_from_multipliers_missing_camera()"
              << std::endl;

    TestFixture fixture;
    auto       &test_dir = fixture.build();

    rta::core::SpectralSolver solver( { test_dir.get_database_path() } );

    std::string illuminant;
    std::string error_message;

    bool success = rta::util::fetch_illuminant_from_multipliers(
        "MissingMake",
        "MissingModel",
        k_wb_multipliers,
        solver,
        1,
        true,
        illuminant,
        error_message );

    OIIO_CHECK_ASSERT( !success );
    ASSERT_CONTAINS(
        error_message,
        "Failed to find spectral data for camera make: 'MissingMake', model: 'MissingModel'." );
}

/// Ensures IDT matrix fetch fails when WB calculation fails.
void test_fetch_matrix_from_illuminant_calculate_wb_failure()
{
    std::cout << std::endl
              << "test_fetch_matrix_from_illuminant_calculate_wb_failure()"
              << std::endl;

    TestFixture fixture;
    auto       &test_dir = fixture
                         .with_camera(
                             "BadWBMatrix",
                             "BadWBMatrixModel",
                             nlohmann::json::array( { "R", "G", "B", "D" } ) )
                         .build();

    rta::core::SpectralSolver solver( { test_dir.get_database_path() } );

    std::vector<std::vector<double>> matrix;
    std::string                      error_message;

    bool success = rta::util::fetch_matrix_from_illuminant(
        "BadWBMatrix",
        "BadWBMatrixModel",
        "D65",
        solver,
        1,
        true,
        matrix,
        error_message );

    OIIO_CHECK_ASSERT( !success );
    // Core library error still goes to stderr
    ASSERT_CONTAINS(
        error_message,
        "Camera needs to be initialised prior to calling SpectralSolver::calculate_WB()." );
    // Util library error now goes to error_message
    ASSERT_CONTAINS(
        error_message, "Failed to calculate IDT matrix from illuminant." );
}

int main( int, char ** )
{
    test_fetch_illuminant_from_multipliers_cache_hit();
    test_fetch_illuminant_from_multipliers_invalid_camera_data();
    test_fetch_illuminant_from_multipliers_invalid_illuminant_file();
    test_fetch_illuminant_from_multipliers_cache_disabled();
    test_fetch_multipliers_from_illuminant_cache_hit();
    test_fetch_multipliers_from_illuminant_failure_clears_output();
    test_fetch_matrix_from_illuminant_cache_hit();
    test_fetch_matrix_from_metadata_cache_hit_and_values();
    test_fetch_matrix_from_metadata_failure_clears_output();
    test_fetch_illuminant_from_multipliers_missing_camera();
    test_fetch_matrix_from_illuminant_calculate_wb_failure();

    return unit_test_failures;
}
