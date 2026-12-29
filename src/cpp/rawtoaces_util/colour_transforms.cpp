// SPDX-License-Identifier: Apache-2.0
// Copyright Contributors to the rawtoaces Project.

#include "colour_transforms.h"
#include "transform_cache.h"

#include <iostream>
#include <assert.h>

namespace rta
{
namespace util
{

/// Constructs an error message for missing data files
///
/// @param data_type The type of data that was not found (e.g., "spectral data", "training data", "observer")
/// @param details Additional details to include in the error message (e.g., path, camera info)
/// @param error_message Output parameter to store the constructed error message
void print_data_error(
    const std::string &data_type,
    const std::string &details,
    std::string       &error_message )
{
    error_message = "Failed to find " + data_type;
    if ( !details.empty() )
    {
        error_message += " " + details;
    }
    error_message +=
        ". Please check the database search path in "
        "RAWTOACES_DATA_PATH.";
}

bool configure_spectral_solver(
    core::SpectralSolver &solver,
    const std::string    &camera_make,
    const std::string    &camera_model,
    const std::string    &illuminant,
    bool                  load_observer,
    bool                  load_training_data,
    std::string          &error_message )
{
    bool success;

    success = solver.find_camera( camera_make, camera_model );
    if ( !success )
    {
        print_data_error(
            "spectral data for camera",
            "make: '" + camera_make + "', model: '" + camera_model + "'",
            error_message );
        return false;
    }

    if ( load_training_data )
    {
        const std::string training_path = "training/training_spectral.json";
        success =
            solver.load_spectral_data( training_path, solver.training_data );
        if ( !success )
        {
            print_data_error(
                "training data", "'" + training_path + "'", error_message );
            return false;
        }
    }

    if ( load_observer )
    {
        const std::string observer_path = "cmf/cmf_1931.json";
        success = solver.load_spectral_data( observer_path, solver.observer );
        if ( !success )
        {
            print_data_error(
                "observer", "'" + observer_path + "'", error_message );
            return false;
        }
    }

    if ( !illuminant.empty() )
    {
        success = solver.find_illuminant( illuminant );

        if ( !success )
        {
            if ( !solver.last_error_message.empty() )
            {
                error_message = solver.last_error_message;
            }
            else
            {
                print_data_error(
                    "illuminant type", "'" + illuminant + "'", error_message );
            }
            return false;
        }
    }

    return true;
}

/// The database search path as a single string, to be used in the cache keys.
/// The same camera can have different spectral data in different databases.
static std::string database_path( const core::SpectralSolver &solver )
{
    // Length prefixes distinguish a single path containing a separator
    // from multiple search directories.
    std::string key;
    for ( const auto &path: solver.get_search_directories() )
        key += std::to_string( path.size() ) + ":" + path;
    return key;
}

std::shared_ptr<const cache::IlluminantAndWBData>
solve_illuminant_from_multipliers(
    const std::string         &camera_make,
    const std::string         &camera_model,
    const std::vector<double> &wb_multipliers,
    core::SpectralSolver      &solver,
    std::string               &error_message )
{
    if ( !configure_spectral_solver(
             solver,
             camera_make,
             camera_model,
             "",
             false,
             false,
             error_message ) )
    {
        return nullptr;
    }

    if ( !solver.find_illuminant( wb_multipliers ) )
    {
        error_message =
            "Failed to find illuminant from white balance multipliers.";
        return nullptr;
    }

    auto  result     = std::make_shared<cache::IlluminantAndWBData>();
    auto &cache_data = *result.get();

    const auto &multipliers = solver.get_WB_multipliers();
    cache_data.first        = solver.illuminant.type;
    cache_data.second[0]    = multipliers[0];
    cache_data.second[1]    = multipliers[1];
    cache_data.second[2]    = multipliers[2];

    error_message = "";
    return result;
}

bool fetch_illuminant_from_multipliers(
    const std::string         &camera_make,
    const std::string         &camera_model,
    const std::vector<double> &wb_multipliers,
    core::SpectralSolver      &solver,
    int                        verbosity,
    bool                       disable_cache,
    std::string               &out_illuminant,
    std::string               &error_message )
{
    assert( wb_multipliers.size() == 3 );

    cache::CameraAndWBDescriptor descriptor = {
        database_path( solver ),
        camera_make,
        camera_model,
        { wb_multipliers[0], wb_multipliers[1], wb_multipliers[2] }
    };

    auto &illuminant_from_WB_cache = cache::get_illuminant_from_WB_cache();

    std::string solve_error;
    const auto  cache_entry = illuminant_from_WB_cache.fetch(
        descriptor,
        [&]() {
            return solve_illuminant_from_multipliers(
                camera_make,
                camera_model,
                wb_multipliers,
                solver,
                solve_error );
        },
        disable_cache,
        verbosity );

    if ( !cache_entry )
    {
        if ( !solve_error.empty() )
        {
            error_message = solve_error;
        }
        return false;
    }

    out_illuminant = cache_entry.get()->first;
    if ( verbosity > 0 )
    {
        std::cerr << "Found illuminant: '" << out_illuminant << "'."
                  << std::endl;
    }

    return true;
}

std::shared_ptr<const cache::WBFromIlluminantData>
solve_multipliers_from_illuminant(
    const std::string    &camera_make,
    const std::string    &camera_model,
    const std::string    &in_illuminant,
    core::SpectralSolver &solver,
    std::string          &error_message )
{
    if ( !configure_spectral_solver(
             solver,
             camera_make,
             camera_model,
             in_illuminant,
             false,
             false,
             error_message ) )
    {
        return nullptr;
    }

    if ( !solver.calculate_WB() )
    {
        error_message = "Failed to calculate white balance multipliers. " +
                        solver.last_error_message;
        return nullptr;
    }

    auto  result     = std::make_shared<cache::WBFromIlluminantData>();
    auto &cache_data = *result.get();

    const auto &multipliers = solver.get_WB_multipliers();
    cache_data[0]           = multipliers[0];
    cache_data[1]           = multipliers[1];
    cache_data[2]           = multipliers[2];

    error_message = "";
    return result;
}

bool fetch_multipliers_from_illuminant(
    const std::string    &camera_make,
    const std::string    &camera_model,
    const std::string    &in_illuminant,
    core::SpectralSolver &solver,
    int                   verbosity,
    bool                  disable_cache,
    std::vector<double>  &out_multipliers,
    std::string          &error_message )
{
    cache::CameraAndIlluminantDescriptor descriptor = {
        database_path( solver ), camera_make, camera_model, in_illuminant
    };

    auto &WB_from_illuminant_cache = cache::get_WB_from_illuminant_cache();

    std::string solve_error;
    const auto  cache_entry = WB_from_illuminant_cache.fetch(
        descriptor,
        [&]() {
            return solve_multipliers_from_illuminant(
                camera_make, camera_model, in_illuminant, solver, solve_error );
        },
        disable_cache,
        verbosity );

    bool success( cache_entry );
    if ( !success && !solve_error.empty() )
    {
        error_message = solve_error;
    }

    if ( success )
    {
        out_multipliers.resize( 3 );
        out_multipliers[0] = cache_entry.get()->at( 0 );
        out_multipliers[1] = cache_entry.get()->at( 1 );
        out_multipliers[2] = cache_entry.get()->at( 2 );

        if ( verbosity > 0 )
        {
            std::cerr << "White balance coefficients:" << std::endl;
            for ( auto &wb_multiplier: out_multipliers )
            {
                std::cerr << wb_multiplier << " ";
            }
            std::cerr << std::endl;
        }
    }
    else
    {
        out_multipliers.resize( 0 );
    }

    return success;
}

std::shared_ptr<const cache::MatrixData> solve_matrix_from_illuminant(
    const std::string    &camera_make,
    const std::string    &camera_model,
    const std::string    &in_illuminant,
    core::SpectralSolver &solver,
    std::string          &error_message )
{
    if ( !configure_spectral_solver(
             solver,
             camera_make,
             camera_model,
             in_illuminant,
             true,
             true,
             error_message ) )
    {
        return nullptr;
    }

    if ( !solver.calculate_WB() )
    {
        error_message = solver.last_error_message;
        return nullptr;
    }

    if ( !solver.calculate_transform() )
    {
        error_message = solver.last_error_message;
        return nullptr;
    }

    auto result = std::make_shared<cache::MatrixData>();

    cache::MatrixData &cache_data = *result.get();

    for ( size_t row = 0; row < 3; row++ )
        for ( size_t col = 0; col < 3; col++ )
            cache_data[row][col] = solver.transform_matrix[row][col];

    return result;
}

bool fetch_matrix_from_illuminant(
    const std::string                &camera_make,
    const std::string                &camera_model,
    const std::string                &in_illuminant,
    core::SpectralSolver             &solver,
    int                               verbosity,
    bool                              disable_cache,
    std::vector<std::vector<double>> &out_matrix,
    std::string                      &error_message )
{
    cache::CameraAndIlluminantDescriptor descriptor = {
        database_path( solver ), camera_make, camera_model, in_illuminant
    };

    auto &matrix_from_illuminant_cache =
        cache::get_matrix_from_illuminant_cache();

    const auto cache_entry = matrix_from_illuminant_cache.fetch(
        descriptor,
        [&]() {
            return solve_matrix_from_illuminant(
                camera_make,
                camera_model,
                in_illuminant,
                solver,
                error_message );
        },
        disable_cache,
        verbosity );

    if ( !cache_entry )
    {
        error_message =
            "Failed to calculate IDT matrix from illuminant. " + error_message;
        return false;
    }

    const auto &matrix = *cache_entry.get();
    out_matrix.resize( 3 );
    for ( size_t row = 0; row < 3; row++ )
    {
        out_matrix[row].resize( 3 );
        for ( size_t col = 0; col < 3; col++ )
            out_matrix[row][col] = matrix[row][col];
    }

    if ( verbosity > 0 )
    {
        std::cerr << "Input Device Transform (IDT) matrix:" << std::endl;
        for ( auto &row: out_matrix )
        {
            std::cerr << "  ";
            for ( auto &col: row )
            {
                std::cerr << col << " ";
            }
            std::cerr << std::endl;
        }
    }

    return true;
}

std::shared_ptr<const cache::MatrixData> solve_matrix_from_metadata(
    const core::Metadata &metadata, std::string &error_message )
{
    core::MetadataSolver solver( metadata );
    if ( !solver.calculate_transform() )
    {
        error_message = solver.last_error_message;
        return nullptr;
    }

    auto  result     = std::make_shared<cache::MatrixData>();
    auto &cache_data = *( result.get() );
    for ( size_t row = 0; row < 3; row++ )
        for ( size_t col = 0; col < 3; col++ )
            cache_data[row][col] = solver.transform_matrix[row][col];
    return result;
}

bool fetch_matrix_from_metadata(
    const core::Metadata             &metadata,
    int                               verbosity,
    bool                              disable_cache,
    std::vector<std::vector<double>> &out_matrix,
    std::string                      &error_message )
{
    cache::MetadataDescriptor descriptor = metadata;

    auto &matrix_from_dng_metadata_cache =
        cache::get_matrix_from_dng_metadata_cache();

    const auto &entry = matrix_from_dng_metadata_cache.fetch(
        descriptor,
        [&]() { return solve_matrix_from_metadata( metadata, error_message ); },
        disable_cache,
        verbosity );

    bool success( entry );
    if ( !success )
    {
        error_message =
            "Failed to calculate transform matrix from DNG metadata. " +
            error_message;
        return false;
    }

    const auto &matrix = *entry.get();
    out_matrix.resize( 3 );
    for ( size_t row = 0; row < 3; row++ )
    {
        out_matrix[row].resize( 3 );
        for ( size_t col = 0; col < 3; col++ )
            out_matrix[row][col] = matrix[row][col];
    }

    if ( verbosity > 0 )
    {
        std::cerr << "Input Device Transform (IDT) matrix:" << std::endl;
        for ( auto &row: out_matrix )
        {
            std::cerr << "  ";
            for ( auto &col: row )
            {
                std::cerr << col << " ";
            }
            std::cerr << std::endl;
        }
    }
    return true;
}

} // namespace util
} // namespace rta
