// SPDX-License-Identifier: Apache-2.0
// Copyright Contributors to the rawtoaces Project.

#ifdef WIN32
#    define WIN32_LEAN_AND_MEAN
#    include <windows.h>
#endif

#include "test_utils.h"
#include "test_data_helpers.h"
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

/// The same camera can be present in several databases. The results cached for
/// one database must not be used for another one.
void test_fetch_uses_the_requested_database()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    // Two databases with different data for the same camera.
    TestFixture fixture1, fixture2;
    auto &test_dir1 = fixture1.with_camera( "DbBrand", "DbModel" ).build();
    auto &test_dir2 = fixture2.with_camera( "DbBrand", "DbModel" ).build();

    const auto               &first = test_dir1.get_database_path();
    rta::core::SpectralSolver solver1( { first, "extra" } );
    rta::core::SpectralSolver solver2( { test_dir2.get_database_path() } );

    std::string camera_path = solver2.collect_data_files( "camera" ).at( 0 );
    rta::core::SpectralData camera;
    OIIO_CHECK_ASSERT( camera.load( camera_path ) );
    for ( auto &value: camera["R"].values )
        value *= 2.0;
    save_spectral_json( camera, camera_path );

    std::vector<double>              multipliers1, multipliers2;
    std::vector<std::vector<double>> matrix1, matrix2;
    std::string                      error_message;

    auto fetch = [&]( rta::core::SpectralSolver        &solver,
                      std::vector<double>              &multipliers,
                      std::vector<std::vector<double>> &matrix ) {
        OIIO_CHECK_ASSERT( rta::util::fetch_multipliers_from_illuminant(
            "DbBrand",
            "DbModel",
            "d55",
            solver,
            0,
            false,
            multipliers,
            error_message ) );
        OIIO_CHECK_ASSERT( rta::util::fetch_matrix_from_illuminant(
            "DbBrand",
            "DbModel",
            "d55",
            solver,
            0,
            false,
            matrix,
            error_message ) );
    };
    fetch( solver1, multipliers1, matrix1 );
    // A single path containing a semicolon is distinct from two paths.
    rta::core::SpectralSolver missing( { first + ";extra" } );
    std::vector<double>       unused;
    OIIO_CHECK_ASSERT( !rta::util::fetch_multipliers_from_illuminant(
        "DbBrand",
        "DbModel",
        "d55",
        missing,
        0,
        false,
        unused,
        error_message ) );
    fetch( solver2, multipliers2, matrix2 );

    OIIO_CHECK_EQUAL_THRESH( multipliers2[0], multipliers1[0] / 2.0, 1e-5 );
    OIIO_CHECK_EQUAL_THRESH( multipliers2[2], multipliers1[2], 1e-5 );

    // The illuminant lookup must see the difference as well.
    std::string illuminant1, illuminant2;
    OIIO_CHECK_ASSERT( rta::util::fetch_illuminant_from_multipliers(
        "DbBrand",
        "DbModel",
        multipliers2,
        solver1,
        0,
        false,
        illuminant1,
        error_message ) );
    OIIO_CHECK_ASSERT( rta::util::fetch_illuminant_from_multipliers(
        "DbBrand",
        "DbModel",
        multipliers2,
        solver2,
        0,
        false,
        illuminant2,
        error_message ) );
    OIIO_CHECK_EQUAL( illuminant2, "d55" );
    OIIO_CHECK_NE( illuminant1, illuminant2 );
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
    test_fetch_illuminant_from_multipliers_cache_disabled();
    test_fetch_multipliers_from_illuminant_cache_hit();
    test_fetch_multipliers_from_illuminant_failure_clears_output();
    test_fetch_uses_the_requested_database();
    test_fetch_matrix_from_illuminant_cache_hit();
    test_fetch_matrix_from_metadata_cache_hit_and_values();
    test_fetch_matrix_from_metadata_failure_clears_output();
    test_fetch_illuminant_from_multipliers_missing_camera();
    test_fetch_matrix_from_illuminant_calculate_wb_failure();

    return unit_test_failures;
}
