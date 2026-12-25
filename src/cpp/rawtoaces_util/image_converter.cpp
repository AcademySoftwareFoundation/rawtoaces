// SPDX-License-Identifier: Apache-2.0
// Copyright Contributors to the rawtoaces Project.

#include <rawtoaces/image_converter.h>
#include <rawtoaces/rawtoaces_core.h>
#include <rawtoaces/usage_timer.h>

#include "transform_cache.h"

#if ( RTA_ENABLE_LENSFUN )
#    include "lens_correction.h"
#endif // ( RTA_ENABLE_LENSFUN )

#include "colour_transforms.h"
#include "exiftool.h"
#include "attributes.h"

#include <array>
#include <filesystem>
#include <iostream>
#include <optional>
#include <set>

#include <OpenImageIO/imageio.h>
#include <OpenImageIO/imagebuf.h>
#include <OpenImageIO/imagebufalgo.h>

namespace rta
{
namespace util
{

/// A private RAII wrapper for UsageTimer to simplify its use without
/// needing to modify the public class.
class UsageTimerWrapper : private UsageTimer
{
public:
    UsageTimerWrapper(
        const std::string &filename, const std::string &message, bool enabled )
        : _filename( filename ), _message( message )
    {
        if ( enabled )
        {
            this->enabled = true;
            reset();
        }
    }

    ~UsageTimerWrapper()
    {
        if ( enabled )
        {
            print( _filename, _message );
        }
    }

private:
    std::string _filename;
    std::string _message;
};

ImageConverter::Settings::LensCorrectionType operator&(
    const ImageConverter::Settings::LensCorrectionType &lhs,
    const ImageConverter::Settings::LensCorrectionType &rhs )
{
    return static_cast<ImageConverter::Settings::LensCorrectionType>(
        static_cast<int>( lhs ) & static_cast<int>( rhs ) );
}

ImageConverter::Settings::LensCorrectionType operator|(
    const ImageConverter::Settings::LensCorrectionType &lhs,
    const ImageConverter::Settings::LensCorrectionType &rhs )
{
    return static_cast<ImageConverter::Settings::LensCorrectionType>(
        static_cast<int>( lhs ) | static_cast<int>( rhs ) );
}

ImageConverter::Settings::LensCorrectionType &operator|=(
    ImageConverter::Settings::LensCorrectionType       &lhs,
    const ImageConverter::Settings::LensCorrectionType &rhs )
{
    lhs = lhs | rhs;
    return lhs;
}

bool operator&&(
    const ImageConverter::Settings::LensCorrectionType &lhs,
    const ImageConverter::Settings::LensCorrectionType &rhs )
{
    return static_cast<int>( lhs ) & static_cast<int>( rhs );
}

struct CameraIdentifier
{
    std::string make;
    std::string model;

    bool is_empty() const { return make.empty() && model.empty(); }

    operator std::string() const
    {
        return "make: '" + make + "', model: '" + model + "'";
    }

    friend std::string
    operator+( const std::string &lhs, const CameraIdentifier &rhs )
    {
        return lhs + static_cast<std::string>( rhs );
    }
};

/**
 * Parse RAW file extensions from an OpenImageIO extension list string.
 *
 * This function contains the string-parsing logic for OIIO's global
 * "extension_list" attribute. It defensively ignores malformed entries
 * and non-RAW formats, returning only lowercase extensions prefixed
 * with a dot.
 *
 * It is intentionally split out to allow direct unit testing of the
 * parsing behavior without depending on OIIO runtime state.
 */
const std::set<std::string>
parse_raw_extensions( const std::string &extensionlist )
{
    std::set<std::string> result;

    std::vector<std::string> groups;
    OIIO::Strutil::split( extensionlist, groups, ";" );

    for ( const auto &group: groups )
    {
        auto colon = group.find( ':' );
        if ( colon == std::string::npos )
            continue;

        std::string format = group.substr( 0, colon );
        if ( format != "raw" )
            continue;

        std::string              extlist = group.substr( colon + 1 );
        std::vector<std::string> extvec;
        OIIO::Strutil::split( extlist, extvec, "," );

        for ( const auto &e: extvec )
            result.insert( "." + OIIO::Strutil::lower( e ) );
    }

    return result;
}

namespace
{

// LibRaw white balance is four multipliers. Spectral illuminant data
// provides three RGB values, so the second green repeats the first.
// Any other length is left unset.
std::optional<std::array<float, 4>>
make_raw_user_multipliers( const std::vector<double> &multipliers )
{
    if ( multipliers.size() != 3 )
        return std::nullopt;

    const float green = static_cast<float>( multipliers[1] );
    return std::array<float, 4>{ static_cast<float>( multipliers[0] ),
                                 green,
                                 static_cast<float>( multipliers[2] ),
                                 green };
}

} // namespace

/**
 * Returns the set of file extensions supported for RAW image processing.
 *
 * The extensions are discovered from OpenImageIO at runtime.
 *
 * This function is the single source of truth for RAW format support and is
 * used both for input file filtering and for the "--list-formats" option.
 *
 * @return A constant reference to the set of supported RAW file extensions.
 */
const std::set<std::string> supported_raw_extensions()
{
    std::string extensionlist;
    OIIO::getattribute( "extension_list", extensionlist );
    return parse_raw_extensions( extensionlist );
}

/**
 * Checks if a file path is valid for processing and adds it to a batch list if appropriate.
 *
 * This function validates that the given path points to a regular file or symbolic link,
 * filters out unwanted files (system files like .DS_Store), and adds valid file paths to
 * the provided batch vector for further processing.
 *
 * @param path The filesystem path to check
 * @param batch Reference to a vector of strings to add valid file paths to
 */
void check_and_add_file(
    const std::filesystem::path &path, std::vector<std::string> &batch )
{
    bool is_regular_file = std::filesystem::is_regular_file( path ) ||
                           std::filesystem::is_symlink( path );
    if ( !is_regular_file )
    {
        std::cerr << "Not a regular file: " << path << std::endl;
        return;
    }

    static const std::set<std::string> ignore_filenames = { ".DS_Store" };
    std::string                        filename = path.filename().string();
    if ( ignore_filenames.count( filename ) )
        return;

    std::string extension = OIIO::Strutil::lower( path.extension().string() );

    // skip files that are not supported RAW formats
    const auto &raw_extensions = supported_raw_extensions();
    if ( raw_extensions.empty() || !raw_extensions.count( extension ) )
        return;

    batch.push_back( path.string() );
}

std::vector<std::vector<std::string>>
collect_image_files( const std::vector<std::string> &paths )
{
    std::vector<std::vector<std::string>> batches( 1 );

    for ( const auto &path: paths )
    {
        if ( !std::filesystem::exists( path ) )
        {
            std::cerr << "File or directory not found: " << path << std::endl;
            continue;
        }

        auto canonical_filename = std::filesystem::canonical( path );

        if ( std::filesystem::is_directory( path ) )
        {
            std::vector<std::string> &curr_batch = batches.emplace_back();
            auto it = std::filesystem::directory_iterator( path );

            for ( auto filename: it )
            {
                check_and_add_file( filename, curr_batch );
            }
        }
        else
        {
            check_and_add_file( path, batches[0] );
        }
    }

    return batches;
}

/// Gets the list of database paths for rawtoaces data files.
///
/// Precedence:
/// 1. If `override_path` is provided (non-empty), use it directly.
/// 2. Else check RAWTOACES_DATA_PATH environment variable.
/// 3. Else fallback to deprecated AMPAS_DATA_PATH (with warning).
/// 4. Else use platform-specific default path.
///
/// @param override_path Optional override path (may contain multiple
///                      directories separated by ':' or ';')
/// @return Vector of unique database directory paths
std::vector<std::string> database_paths( const std::string &override_path = "" )
{
    std::vector<std::string> result;

#if defined( WIN32 ) || defined( WIN64 )
    const std::string separator    = ";";
    const std::string default_path = ".";
#elif defined( __APPLE__ )
    const std::string separator   = ":";
    const std::string legacy_path = "/usr/local/include/rawtoaces/data";
    const std::string default_path =
        "/usr/local/share/rawtoaces/data" + separator +
        "/opt/homebrew/share/rawtoaces/data" + separator + legacy_path;
#else
    const std::string separator   = ":";
    const std::string legacy_path = "/usr/local/include/rawtoaces/data";
    const std::string default_path =
        "/usr/local/share/rawtoaces/data" + separator + legacy_path;
#endif

    std::string path;

    if ( !override_path.empty() )
    {
        path = override_path;
    }
    else
    {
        const char *path_from_env = getenv( "RAWTOACES_DATA_PATH" );
        if ( !path_from_env )
        {
            // Fallback to the old environment variable.
            path_from_env = getenv( "AMPAS_DATA_PATH" );

            if ( path_from_env )
            {
                std::cerr << "Warning: The environment variable "
                          << "AMPAS_DATA_PATH is now deprecated. Please use "
                          << "RAWTOACES_DATA_PATH instead." << std::endl;
            }
        }

        if ( path_from_env )
        {
            path = path_from_env;
        }
        else
        {
            path = default_path;
        }
    }

    OIIO::Strutil::split( path, result, separator );

    return result;
}

bool update_database_directories(
    std::vector<std::string> &database_directories,
    std::string              &error_message,
    const std::string        &override_path = "" )
{
    if ( database_directories.empty() )
        database_directories = database_paths( override_path );

    bool found_database = false;
    for ( auto &directory: database_directories )
    {
        std::filesystem::path dir_path( directory );
        std::error_code       error_code;

        static const std::vector<std::string> subdirs = {
            "camera", "cmf", "illuminant", "training"
        };

        for ( auto &subdir: subdirs )
        {
            if ( std::filesystem::is_directory(
                     dir_path / subdir, error_code ) )
            {
                found_database = true;
                break;
            }
        }

        if ( found_database )
            break;
    }

    if ( !found_database )
    {
        error_message =
            "Spectral measurements database not found. "
            "Please provide the database path using the "
            "RAWTOACES_DATA_PATH environment variable.";
        return false;
    }

    return true;
}

/// Get camera info (with make and model) from image metadata or custom settings.
///
/// Returns camera information using custom settings if provided, otherwise
/// extracts from image metadata. Returns an empty `CameraIdentifier` if required metadata is missing.
///
/// @param spec Image specification containing metadata
/// @param settings Converter settings with optional custom camera info
/// @param error_message Output parameter to capture an error message if the function returns an empty `CameraIdentifier`
/// @return `CameraIdentifier` with make and model, or empty if unavailable
CameraIdentifier get_camera_identifier(
    const OIIO::ImageSpec          &spec,
    const ImageConverter::Settings &settings,
    std::string                    &error_message )
{
    std::string camera_make  = settings.custom_camera_make;
    std::string camera_model = settings.custom_camera_model;

    if ( camera_make.empty() )
    {
        camera_make = spec["cameraMake"];
        if ( camera_make.empty() )
        {
            error_message =
                "Missing the camera manufacturer name in the file "
                "metadata.";
            return CameraIdentifier();
        }
    }

    if ( camera_model.empty() )
    {
        camera_model = spec["cameraModel"];
        if ( camera_model.empty() )
        {
            error_message =
                "Missing the camera model name in the file metadata.";
            return CameraIdentifier();
        }
    }

    return { camera_make, camera_model };
}

/// Prepares spectral transformation matrices for RAW to ACES conversion
///
/// This method initializes a spectral solver to find the appropriate camera data,
/// loads training and observer spectral data, determines the illuminant (either from
/// settings or by analyzing white balance multipliers), calculates white balance
/// coefficients, and computes the IDT matrix.
///
/// @param image_spec OpenImageIO image specification containing metadata
/// @param settings ImageConverter settings including illuminant and verbosity
/// @param WB_multipliers White balance multipliers (output; if illuminant is empty and size is 4, used as a 'raw:pre_mul' hint)
/// @param out_transform_matrix Output transform matrix (3x3) applied by `apply_matrix`
/// @param error_message Output parameter to capture error message if function returns false
/// @return true if transformation matrices were successfully prepared, false otherwise
bool prepare_transform_spectral(
    const OIIO::ImageSpec            &image_spec,
    const ImageConverter::Settings   &settings,
    std::vector<double>              &WB_multipliers,
    std::vector<std::vector<double>> &out_transform_matrix,
    std::string                      &out_found_illuminant,
    std::string                      &error_message )
{
    // Initialize and validate camera identification
    std::string lower_illuminant = OIIO::Strutil::lower( settings.illuminant );

    CameraIdentifier camera_identifier =
        get_camera_identifier( image_spec, settings, error_message );
    if ( camera_identifier.is_empty() )
        return false;

    bool success = false;

    // Initialize spectral solver
    core::SpectralSolver solver( settings.database_directories );
    solver.verbosity = settings.verbosity;

    if ( lower_illuminant.empty() )
    {
        // Auto-detect illuminant from white balance multipliers
        std::vector<double> tmp_wb_multipliers( 4 );

        if ( WB_multipliers.size() == 4 )
        {
            for ( int i = 0; i < 3; i++ )
                tmp_wb_multipliers[i] = WB_multipliers[i];
        }
        else
        {
            // Extract white balance from RAW metadata
            auto attr = image_spec.find_attribute(
                "raw:pre_mul", OIIO::TypeDesc( OIIO::TypeDesc::FLOAT, 4 ) );
            if ( attr )
            {
                for ( int i = 0; i < 4; i++ )
                    tmp_wb_multipliers[i] =
                        static_cast<double>( attr->get_float_indexed( i ) );
            }
        }

        // Average green channels if 4-channel data
        if ( tmp_wb_multipliers[3] != 0 )
            tmp_wb_multipliers[1] =
                ( tmp_wb_multipliers[1] + tmp_wb_multipliers[3] ) / 2.0;
        tmp_wb_multipliers.resize( 3 );

        // Normalize white balance multipliers to the green channel, to match
        // the multipliers the solver calculates for each known illuminant.
        const double green = tmp_wb_multipliers[1];
        if ( green > 0 && green != 1 )
            for ( int i = 0; i < 3; i++ )
                tmp_wb_multipliers[i] /= green;

        success = fetch_illuminant_from_multipliers(
            camera_identifier.make,
            camera_identifier.model,
            tmp_wb_multipliers,
            solver,
            settings.verbosity,
            settings.disable_cache,
            out_found_illuminant,
            error_message );

        if ( !success )
        {
            return false;
        }
    }
    else
    {
        // Calculate white balance for specified illuminant

        success = fetch_multipliers_from_illuminant(
            camera_identifier.make,
            camera_identifier.model,
            lower_illuminant,
            solver,
            settings.verbosity,
            settings.disable_cache,
            WB_multipliers,
            error_message );

        if ( !success )
        {
            return false;
        }

        out_found_illuminant = lower_illuminant;
    }

    // Calculate Input Device Transform (IDT) matrix.
    success = fetch_matrix_from_illuminant(
        camera_identifier.make,
        camera_identifier.model,
        out_found_illuminant,
        solver,
        settings.verbosity,
        settings.disable_cache,
        out_transform_matrix,
        error_message );

    if ( !success )
    {
        return false;
    }

    return true;
}

/// Prepares DNG transformation matrices for RAW to ACES conversion
///
/// This method extracts DNG metadata including baseline exposure, neutral RGB values,
/// and calibration matrices for two illuminants, then uses a MetadataSolver to calculate
/// the Input Device Transform (IDT) matrix. The Chromatic Adaptation Transform (CAT)
/// matrix is not applied for DNG files as chromatic adaptation is handled differently.
///
/// @param image_spec OpenImageIO image specification containing DNG metadata
/// @param settings ImageConverter settings including verbosity level
/// @param wb_multipliers Camera white balance multipliers (e.g. from `raw:pre_mul`) used to derive neutral RGB
/// @param IDT_matrix Output Input Device Transform matrix (3x3 matrix)
/// @param CAT_matrix Output Chromatic Adaptation Transform matrix (cleared for DNG)
/// @param error_message Output parameter to capture error message if function returns false
/// @return true if transformation matrices were successfully prepared, false otherwise
bool prepare_transform_DNG(
    const OIIO::ImageSpec            &image_spec,
    const ImageConverter::Settings   &settings,
    const std::vector<double>        &wb_multipliers,
    std::vector<std::vector<double>> &IDT_matrix,
    std::vector<std::vector<double>> &CAT_matrix,
    std::string                      &error_message )
{
    // Step 1: Extract basic DNG metadata
    core::Metadata metadata;

    metadata.baseline_exposure = static_cast<double>(
        image_spec.get_float_attribute( "raw:dng:baseline_exposure" ) );

    // Step 2: Extract neutral RGB values from camera multipliers
    // Spectral white balancing provides 3 values, the other methods provide 4.
    if ( wb_multipliers.size() == 3 || wb_multipliers.size() == 4 )
    {
        double r  = wb_multipliers[0];
        double g  = wb_multipliers[1];
        double b  = wb_multipliers[2];
        double g2 = wb_multipliers.size() == 4 ? wb_multipliers[3] : 0.0;

        if ( std::abs( g2 ) > 1e-9 )
        {
            g = ( g + g2 ) * 0.5;
        }

        assert( std::abs( r ) > 1e-9 );
        assert( std::abs( g ) > 1e-9 );
        assert( std::abs( b ) > 1e-9 );

        metadata.neutral_RGB.resize( 3 );
        metadata.neutral_RGB[0] = 1.0 / r;
        metadata.neutral_RGB[1] = 1.0 / g;
        metadata.neutral_RGB[2] = 1.0 / b;
    }
    else
    {
        metadata.neutral_RGB.resize( 0 );
    }

    // The neutral is used to undo the white balancing applied by LibRaw, which
    // scales the multipliers so that the smallest one is 1. Do the same here,
    // so that only the ratio of the multipliers affects the result.
    if ( !metadata.neutral_RGB.empty() )
    {
        const double max_value = *std::max_element(
            metadata.neutral_RGB.begin(), metadata.neutral_RGB.end() );
        for ( auto &value: metadata.neutral_RGB )
            value /= max_value;
    }

    // Step 3: Extract calibration data for two illuminants
    for ( size_t k = 0; k < 2; k++ )
    {
        auto &calibration = metadata.calibration[k];
        calibration.XYZ_to_RGB_matrix.resize( 9 );
        calibration.camera_calibration_matrix.resize( 9 );

        auto index_string = std::to_string( k + 1 );

        // Extract illuminant type for this calibration
        auto key = "raw:dng:calibration_illuminant" + index_string;
        metadata.calibration[k].illuminant =
            static_cast<unsigned short>( image_spec.get_int_attribute( key ) );

        // Extract XYZ to RGB color matrix
        auto key1         = "raw:dng:color_matrix" + index_string;
        auto matrix1_attr = image_spec.find_attribute(
            key1, OIIO::TypeDesc( OIIO::TypeDesc::FLOAT, 12 ) );
        if ( matrix1_attr )
        {
            for ( int i = 0; i < 3; i++ )
            {
                for ( int j = 0; j < 3; j++ )
                {
                    calibration.XYZ_to_RGB_matrix[i * 3 + j] =
                        static_cast<double>(
                            matrix1_attr->get_float_indexed( i * 3 + j ) );
                }
            }
        }

        // Extract camera calibration matrix
        auto key2         = "raw:dng:camera_calibration" + index_string;
        auto matrix2_attr = image_spec.find_attribute(
            key2, OIIO::TypeDesc( OIIO::TypeDesc::FLOAT, 16 ) );
        if ( matrix2_attr )
        {
            for ( int i = 0; i < 3; i++ )
            {
                for ( int j = 0; j < 3; j++ )
                {
                    calibration.camera_calibration_matrix[i * 3 + j] =
                        static_cast<double>(
                            matrix2_attr->get_float_indexed( i * 4 + j ) );
                }
            }
        }
    }

    // Step 4: Clear CAT matrix (not used for DNG)
    // Do not apply CAT for DNG
    CAT_matrix.resize( 0 );

    // Step 5: Calculate IDT matrix using metadata solver
    return fetch_matrix_from_metadata(
        metadata,
        settings.verbosity,
        settings.disable_cache,
        IDT_matrix,
        error_message );
}

void prepare_transform_nonDNG(
    std::vector<std::vector<double>> &transform_matrix,
    std::vector<std::vector<double>> &CAT_matrix )
{
    rta::core::XYZD65Solver solver;
    solver.calculate_transform();
    transform_matrix = solver.transform_matrix;

    // clang-format off
    // Colour adaptation from D65 to the ACES white point
    static const std::vector<std::vector<double> > CAT_D65_to_ACES = {
        {  1.0097583639200136,      0.0050178093846550455, -0.015058389092388141  },
        {  0.0036602813378778347,   1.0030138169214682,    -0.0059802329456399824 },
        { -0.00029980928869024906, -0.0010516909063249997,  0.92820279627476576   }
    };
    // clang-format on

    CAT_matrix = CAT_D65_to_ACES;
}

const char *HelpString =
    R"(Rawtoaces converts raw image files from a digital camera to 
the Academy Colour Encoding System (ACES) compliant images.
The process consists of two parts:
- the colour values get converted from the camera native colour 
space to the ACES AP0 (see "SMPTE ST 2065-1"), and 
- the image file gets converted from the camera native raw 
file format to the ACES Image Container file format 
(see "SMPTE ST 2065-4").

Rawtoaces supports the following white-balancing modes:
- "metadata" uses the white-balancing coefficients from the raw 
image file, provided by the camera.
- "illuminant" performs white balancing to the illuminant, 
provided in the "--illuminant" parameter. The list of the 
supported illuminants can be seen using the 
"--list-illuminants" parameter. This mode requires spectral 
sensitivity data for the camera model the image comes from. 
The list of cameras such data is available for, can be 
seen using the "--list-cameras" parameter. In addition to the named 
illuminants, which are stored under ${RAWTOACES_DATA_PATH}/illuminant, 
blackbody illuminants of a given colour temperature can me used (use 'K' 
suffix, i.e. '3200K'), as well as daylight illuminants (use the 'D' 
prefix, i.e. 'D65').
- "box" performs white-balancing to make the given region of 
the image appear neutral gray. The box position (origin and size) 
can be specified using the "--wb-box" parameter. In case no such 
parameter provided, the whole image is used for white-balancing.
- "custom" uses the custom white balancing coefficients 
provided using the "--custom-wb" parameter.

Rawtoaces supports the following methods of color matrix 
computation:
- "auto" (recommended) first tries the "spectral" method if 
spectral sensitivity data for the camera is available. If not, 
it falls back to "metadata". This avoids failures when spectral 
data is missing while still using the most accurate method 
when possible.
- "spectral" uses the camera sensor's spectral sensitivity data 
to compute the optimal matrix. This mode requires spectral 
sensitivity data for the camera model the image comes from. 
The list of cameras such data is available for, can be 
seen using the "--list-cameras" parameter.
- "metadata" uses the matrix (matrices) contained in the raw 
image file metadata. This mode works best with the images using 
the DNG format, as the DNG standard mandates the presense of 
such matrices.
- "Adobe" uses the Adobe coefficients provided by LibRaw. 
- "custom" uses a user-provided camera RGB to ACES AP0 conversion matrix.
A matrix can be specified using the "--custom-mat" parameter. It is applied
directly, without an additional XYZ to ACES conversion.

The paths rawtoaces uses to search for the spectral sensitivity 
data can be specified in the RAWTOACES_DATA_PATH environment 
variable.
)";

const char *UsageString = R"(
    rawtoaces --wb-method METHOD --mat-method METHOD [PARAMS] path/to/dir/or/file ...
Examples: 
    rawtoaces --wb-method metadata --mat-method metadata raw_file.dng
    rawtoaces --wb-method illuminant --illuminant 3200K --mat-method spectral raw_file.cr3
)";

/// Validates command-line parameter consistency with selected processing mode
///
/// This template function ensures that command-line parameters are properly configured
/// for the selected processing mode. It validates parameter count, provides appropriate
/// warnings for missing or incorrect parameters, and executes callback functions based
/// on validation results. The function handles two main scenarios: when the parameter
/// is required for the current mode (is_correct_mode=true) and when it should not be
/// provided for the current mode (is_correct_mode=false).
///
/// @param mode_name Name of the mode being checked (e.g., "wb-method", "mat-method")
/// @param mode_value Value of the mode (e.g., "illuminant", "spectral", "metadata")
/// @param param_name Name of the parameter being validated (e.g., "illuminant", "custom-wb")
/// @param param_value Vector of parameter values to validate
/// @param correct_size Expected number of values for the parameter
/// @param default_value_message Message explaining default behavior when parameter is missing
/// @param is_correct_mode Whether the current mode matches the expected mode for this parameter
/// @param on_success Callback function to execute on successful validation
/// @param on_failure Callback function to execute on validation failure
/// @return true if parameter is valid for the current mode, false otherwise
template <typename T, typename F1, typename F2>
bool check_param(
    const std::string    &mode_name,
    const std::string    &mode_value,
    const std::string    &param_name,
    const std::vector<T> &param_value,
    size_t                correct_size,
    const std::string    &default_value_message,
    bool                  is_correct_mode,
    F1                    on_success,
    F2                    on_failure )
{
    if ( is_correct_mode )
    {
        if ( param_value.size() == correct_size )
        {
            on_success();
            return true;
        }
        else
        {
            bool param_not_provided =
                ( param_value.size() == 0 ) ||
                ( ( param_value.size() == 1 ) && ( param_value[0] == 0 ) );
            if ( param_not_provided )
            {
                std::cerr << "Warning: " << mode_name << " was set to \""
                          << mode_value << "\", but no \"--" << param_name
                          << "\" parameter provided. " << default_value_message
                          << std::endl;

                on_failure();
                return false;
            }

            std::cerr << "Warning: The parameter \"" << param_name
                      << "\" must have " << correct_size << " values. "
                      << default_value_message << std::endl;

            on_failure();
            return false;
        }
    }
    else
    {
        bool param_provided =
            ( param_value.size() > 1 ) ||
            ( ( param_value.size() == 1 ) && ( param_value[0] != 0 ) );
        if ( param_provided )
        {
            std::cerr << "Warning: the \"--" << param_name
                      << "\" parameter provided, but the " << mode_name
                      << " is different from \"" << mode_value << "\". "
                      << default_value_message << std::endl;

            on_failure();
            return false;
        }
        else
        {
            // Incorrect mode and no parameter. We don't want any mode-specific parameters parsed when we are in wrong mode.
            return true;
        }
    }
}

void ImageConverter::init_parser( OIIO::ArgParse &arg_parser )
{
    arg_parser.intro( HelpString );
    arg_parser.usage( UsageString );
    arg_parser.print_defaults( true );
    arg_parser.add_help( true );

#if OIIO_VERSION >= OIIO_MAKE_VERSION( 2, 4, 0 )
    arg_parser.add_version( RAWTOACES_VERSION );
#endif

    arg_parser.arg( "--wb-method" )
        .help(
            "White balance method. Supported options: metadata, illuminant, "
            "box, custom." )
        .metavar( "STR" )
        .defaultval( "metadata" )
        .action( OIIO::ArgParse::store() );

    arg_parser.arg( "--mat-method" )
        .help(
            "IDT matrix calculation method. Supported options: auto, spectral, "
            "metadata, Adobe, custom." )
        .metavar( "STR" )
        .defaultval( "auto" )
        .action( OIIO::ArgParse::store() );

    arg_parser.arg( "--illuminant" )
        .help( "Illuminant for white balancing. (default: D55)" )
        .metavar( "STR" )
        .action( OIIO::ArgParse::store() );

    arg_parser.arg( "--wb-box" )
        .help(
            "Box to use for white balancing. (default: (0,0,0,0) - full "
            "image)" )
        .nargs( 4 )
        .metavar( "X Y W H" )
        .action( OIIO::ArgParse::store<int>() );

    arg_parser.arg( "--custom-wb" )
        .help( "Custom white balance multipliers." )
        .nargs( 4 )
        .metavar( "R G B G" )
        .action( OIIO::ArgParse::store<float>() );

    arg_parser.arg( "--custom-mat" )
        .help(
            "Custom camera RGB to ACES AP0 matrix, applied directly without "
            "an additional XYZ to ACES conversion." )
        .nargs( 9 )
        .metavar( "Rr Rg Rb Gr Gg Gb Br Bg Bb" )
        .action( OIIO::ArgParse::store<float>() );

    arg_parser.arg( "--custom-camera-make" )
        .help(
            "Camera manufacturer name to be used for spectral sensitivity "
            "curves lookup. "
            "If present, overrides the value stored in the file metadata." )
        .metavar( "STR" )
        .action( OIIO::ArgParse::store() );

    arg_parser.arg( "--custom-camera-model" )
        .help(
            "Camera model name to be used for spectral sensitivity "
            "curves lookup. "
            "If present, overrides the value stored in the file metadata." )
        .metavar( "STR" )
        .action( OIIO::ArgParse::store() );

    arg_parser.arg( "--headroom" )
        .help( "Highlight headroom factor." )
        .metavar( "VAL" )
        .defaultval( 6.0f )
        .action( OIIO::ArgParse::store<float>() );

    arg_parser.arg( "--scale" )
        .help( "Additional scaling factor to apply to the pixel values." )
        .metavar( "VAL" )
        .defaultval( 1.0f )
        .action( OIIO::ArgParse::store<float>() );

#if ( RTA_ENABLE_LENSFUN )

    arg_parser.separator( "Lens correction:" );

    arg_parser.arg( "--lens-correction" )
        .help(
            "Lens correction types to be applied to the images. Specify a "
            "string containing the following symbols in any order: "
            "'c' - chromatic aberration, 'd' - distortion, 'v' - vignetting; "
            "or 'a' - enable all." )
        .metavar( "STR" )
        .action( OIIO::ArgParse::store() );

    arg_parser.arg( "--require-lens-correction" )
        .help(
            "Image conversion will fail if this flag is set to true and lens "
            "correction can not be performed. If the flag was not set, a "
            "warning will be issued and conversion continued without lens "
            "correction." )
        .action( OIIO::ArgParse::store_true() );

    arg_parser.arg( "--custom-lens-make" )
        .help(
            "Lens manufacturer name to be used for lens correction. "
            "If present, overrides the value stored in the file metadata." )
        .metavar( "STR" )
        .action( OIIO::ArgParse::store() );

    arg_parser.arg( "--custom-lens-model" )
        .help(
            "Lens model name to be used for lens correction. "
            "If present, overrides the value stored in the file metadata." )
        .metavar( "STR" )
        .action( OIIO::ArgParse::store() );

    arg_parser.arg( "--custom-aperture" )
        .help(
            "Lens aperture (F-number) to be used for lens correction "
            "If present, overrides the value stored in the file metadata." )
        .metavar( "VAL" )
        .action( OIIO::ArgParse::store<float>() );

    arg_parser.arg( "--custom-focal-length" )
        .help(
            "Lens focal length (in mm) to be used for lens correction "
            "If present, overrides the value stored in the file metadata." )
        .metavar( "VAL" )
        .action( OIIO::ArgParse::store<float>() );

    arg_parser.arg( "--custom-focus-distance" )
        .help(
            "Lens focus distance to be used for lens correction "
            "If present, overrides the value stored in the file metadata." )
        .metavar( "VAL" )
        .action( OIIO::ArgParse::store<float>() );

#endif // ( RTA_ENABLE_LENSFUN )

    arg_parser.separator( "General options:" );

    arg_parser.arg( "--overwrite" )
        .help(
            "Allows overwriting existing files. If not set, trying to write "
            "to an existing file will generate an error." )
        .action( OIIO::ArgParse::store_true() );

    arg_parser.arg( "--data-dir" )
        .help(
            "Directory containing rawtoaces spectral sensitivity and illuminant "
            "data files. Overrides the default search path and the "
            "RAWTOACES_DATA_PATH environment variable." )
        .metavar( "STR" )
        .action( OIIO::ArgParse::store() );

    arg_parser.arg( "--output-dir" )
        .help(
            "The directory to write the output files to. "
            "This gets applied to every input directory, so it is better to "
            "be used with a single input directory." )
        .metavar( "STR" )
        .action( OIIO::ArgParse::store() );

    arg_parser.arg( "--create-dirs" )
        .help( "Create output directories if they don't exist." )
        .action( OIIO::ArgParse::store_true() );

    arg_parser.arg( "--compression" )
        .help(
            "Output file compression type. Supported options: none, rle, "
            "zip, zips, piz, pxr24, b44, b44a, dwaa, dwab, htj2k256, htj2k32. "
            "(default: none)" )
        .metavar( "STR" )
        .action( OIIO::ArgParse::store() );

    arg_parser.separator( "Raw conversion options:" );

    arg_parser.arg( "--auto-bright" )
        .help( "Enable automatic exposure adjustment." )
        .action( OIIO::ArgParse::store_true() );

    arg_parser.arg( "--adjust-maximum-threshold" )
        .help(
            "Automatically lower the linearity threshold provided in the "
            "metadata by this scaling factor." )
        .metavar( "VAL" )
        .defaultval( 0.75f )
        .action( OIIO::ArgParse::store<float>() );

    arg_parser.arg( "--black-level" )
        .help( "If >= 0, override the black level." )
        .metavar( "VAL" )
        .defaultval( -1 )
        .action( OIIO::ArgParse::store<int>() );

    arg_parser.arg( "--saturation-level" )
        .help(
            "If not 0, override the level which appears to be saturated "
            "after normalisation." )
        .metavar( "VAL" )
        .defaultval( 0 )
        .action( OIIO::ArgParse::store<int>() );

    arg_parser.arg( "--chromatic-aberration" )
        .help(
            "Red and blue scale factors for chromatic aberration correction. "
            "The value of 1 means no correction." )
        .metavar( "R B" )
        .nargs( 2 )
        .defaultval( 1.0f )
        .action( OIIO::ArgParse::store<float>() );

    arg_parser.arg( "--half-size" )
        .help( "If present, decode image at half size resolution." )
        .action( OIIO::ArgParse::store_true() );

    arg_parser.arg( "--highlight-mode" )
        .help( "0 = clip, 1 = unclip, 2 = blend, 3..9 = rebuild." )
        .metavar( "VAL" )
        .defaultval( 0 )
        .action( OIIO::ArgParse::store<int>() );

    arg_parser.arg( "--crop-box" )
        .help(
            "Apply custom crop. If not present, the default crop is applied, "
            "which should match the crop of the in-camera JPEG." )
        .nargs( 4 )
        .metavar( "X Y W H" )
        .action( OIIO::ArgParse::store<int>() );

    arg_parser.arg( "--crop-mode" )
        .help(
            "Cropping mode. Supported options: 'off' (write out the full "
            "sensor area), 'soft' (write out full image, mark the crop as the "
            "display window), 'hard' (write out only the crop area)." )
        .metavar( "STR" )
        .defaultval( "soft" )
        .action( OIIO::ArgParse::store() );

    arg_parser.arg( "--flip" )
        .help(
            "If not -1, override the orientation specified in the metadata. "
            "Uses the LibRaw codes, which are different from EXIF: "
            "0 = none, 3 = 180 deg, 5 = 90 deg CCW, 6 = 90 deg CW." )
        .metavar( "VAL" )
        .defaultval( -1 )
        .action( OIIO::ArgParse::store<int>() );

    arg_parser.arg( "--denoise-threshold" )
        .help( "Wavelet denoising threshold" )
        .metavar( "VAL" )
        .defaultval( 0 )
        .action( OIIO::ArgParse::store<int>() );

    arg_parser.arg( "--demosaic" )
        .help(
            "Demosaicing algorithm. Supported options: 'linear', 'VNG', 'PPG', "
            "'AHD', 'DCB', 'DHT', 'AAHD'." )
        .metavar( "STR" )
        .defaultval( "AHD" )
        .action( OIIO::ArgParse::store() );

    arg_parser.arg( "--bad-pixels-path" )
        .help( "Path to a file describing bad pixels in the libraw format." )
        .metavar( "STR" )
        .action( OIIO::ArgParse::store() );

    arg_parser.separator( "Benchmarking and debugging:" );

    arg_parser.arg( "--list-formats" )
        .help( "Shows the list of formats supported for RAW processing." )
        .action( OIIO::ArgParse::store_true() );

    arg_parser.arg( "--list-cameras" )
        .help( "Shows the list of cameras supported in spectral mode." )
        .action( OIIO::ArgParse::store_true() );

    arg_parser.arg( "--list-illuminants" )
        .help( "Shows the list of illuminants supported in spectral mode." )
        .action( OIIO::ArgParse::store_true() );

    arg_parser.arg( "--use-timing" )
        .help( "Log the execution time of each step of image processing." )
        .action( OIIO::ArgParse::store_true() );

    arg_parser.arg( "--disable-cache" )
        .help( "Disable the colour transform cache." )
        .action( OIIO::ArgParse::store_true() );

    arg_parser.arg( "--disable-exiftool" )
        .help( "Disable using exiftool to fetch missing metadata." )
        .action( OIIO::ArgParse::store_true() );

    arg_parser.arg( "--keep-diagnostic-attributes" )
        .help(
            "Keep the diagnostic attributes in the output EXR file. "
            "The attributes contain information about the transforms "
            "applied to the image and start with the prefix \"rta\"." )
        .action( OIIO::ArgParse::store_true() );

    arg_parser.arg( "--verbose" )
        .help(
            "(-v) Print progress messages. "
            "Repeat -v to increase verbosity (e.g. -v -v, -v -v -v)." )
        .action( [&]( OIIO::cspan<const char *> /* argv */ ) {
            settings.verbosity++;
        } );

    arg_parser.arg( "-v" ).hidden().action(
        [&]( OIIO::cspan<const char *> /* argv */ ) { settings.verbosity++; } );
}

bool ImageConverter::parse_parameters( const OIIO::ArgParse &arg_parser )
{
    std::string data_dir = arg_parser["data-dir"].get();
    if ( data_dir.size() )
    {
        settings.database_directories = database_paths( data_dir );
    }
    else
    {
        settings.database_directories = database_paths();
    }

    if ( arg_parser["list-formats"].get<int>() )
    {
        auto formats = get_supported_formats();
        std::cout
            << std::endl
            << "RAW processing is available for the following input formats:"
            << std::endl
            << OIIO::Strutil::join( formats, "\n" ) << std::endl;
        exit( 0 );
    }

    if ( arg_parser["list-cameras"].get<int>() )
    {
        std::string error_message;
        if ( !update_database_directories(
                 settings.database_directories, error_message, data_dir ) )
        {
            last_error_message = error_message;
            status             = Status::DatabaseNotFound;
            return false;
        }

        auto cameras = get_supported_cameras();
        std::cout
            << std::endl
            << "Spectral sensitivity data is available for the following cameras:"
            << std::endl
            << OIIO::Strutil::join( cameras, "\n" ) << std::endl;
        exit( 0 );
    }

    if ( arg_parser["list-illuminants"].get<int>() )
    {
        std::string error_message;
        if ( !update_database_directories(
                 settings.database_directories, error_message, data_dir ) )
        {
            last_error_message = error_message;
            status             = Status::DatabaseNotFound;
            return false;
        }

        auto illuminants = get_supported_illuminants();
        std::cout << std::endl
                  << "The following illuminants are supported:" << std::endl
                  << OIIO::Strutil::join( illuminants, "\n" ) << std::endl;
        exit( 0 );
    }

    std::string WB_method = arg_parser["wb-method"].get();

    if ( WB_method == "metadata" )
    {
        settings.WB_method = Settings::WBMethod::Metadata;
    }
    else if ( WB_method == "illuminant" )
    {
        settings.WB_method = Settings::WBMethod::Illuminant;
    }
    else if ( WB_method == "box" )
    {
        settings.WB_method = Settings::WBMethod::Box;
    }
    else if ( WB_method == "custom" )
    {
        settings.WB_method = Settings::WBMethod::Custom;
    }
    else
    {
        status = Status::ConfigurationError;
        last_error_message =
            "Unsupported white balancing method: '" + WB_method +
            "'. The following methods are supported: metadata, illuminant, "
            "box, custom.";
        return false;
    }

    std::string matrix_method = arg_parser["mat-method"].get();

    if ( matrix_method == "auto" )
    {
        settings.matrix_method = Settings::MatrixMethod::Auto;
    }
    else if ( matrix_method == "spectral" )
    {
        settings.matrix_method = Settings::MatrixMethod::Spectral;
    }
    else if ( matrix_method == "metadata" )
    {
        settings.matrix_method = Settings::MatrixMethod::Metadata;
    }
    else if ( matrix_method == "Adobe" )
    {
        settings.matrix_method = Settings::MatrixMethod::Adobe;
    }
    else if ( matrix_method == "custom" )
    {
        settings.matrix_method = Settings::MatrixMethod::Custom;
    }
    else
    {
        status = Status::ConfigurationError;
        last_error_message =
            "Unsupported matrix method: '" + matrix_method +
            "'. The following methods are supported: auto, spectral, "
            "metadata, Adobe, custom.";
        return false;
    }

    settings.illuminant        = arg_parser["illuminant"].get();
    bool is_illuminant_defined = !settings.illuminant.empty();
    bool is_WB_method_illuminant =
        settings.WB_method == Settings::WBMethod::Illuminant;

    if ( is_WB_method_illuminant && !is_illuminant_defined )
    {
        std::cerr << "Warning: the white balancing method was set to "
                  << "\"illuminant\", but no \"--illuminant\" parameter "
                  << "provided. D55 will be used as default." << std::endl;

        std::string default_illuminant = "D55";
        settings.illuminant            = default_illuminant;
    }
    else if ( !is_WB_method_illuminant && is_illuminant_defined )
    {
        std::cerr << "Warning: the \"--illuminant\" parameter provided "
                  << "but the white balancing mode different from "
                  << "\"illuminant\" "
                  << "requested. The custom illuminant will be ignored."
                  << std::endl;
    }

    auto WB_box = arg_parser["wb-box"].as_vec<int>();
    check_param(
        "white balancing mode",
        "box",
        "wb-box",
        WB_box,
        4,
        "The box will be ignored.",
        settings.WB_method == Settings::WBMethod::Box,
        [&]() {
            for ( int i = 0; i < 4; i++ )
                settings.WB_box[i] = WB_box[i];
        },
        [&]() {
            for ( int i = 0; i < 4; i++ )
                settings.WB_box[i] = 0;
        } );

    auto custom_WB = arg_parser["custom-wb"].as_vec<float>();
    check_param(
        "white balancing mode",
        "custom",
        "custom-wb",
        custom_WB,
        4,
        "The scalers will be ignored. The default values of (1, 1, 1, 1) will be used",
        settings.WB_method == Settings::WBMethod::Custom,
        [&]() {
            for ( int i = 0; i < 4; i++ )
                settings.custom_WB[i] = custom_WB[i];
        },
        [&]() {
            for ( int i = 0; i < 4; i++ )
                settings.custom_WB[i] = 1.0;
        } );

    auto custom_matrix = arg_parser["custom-mat"].as_vec<float>();
    check_param(
        "matrix mode",
        "custom",
        "custom-mat",
        custom_matrix,
        9,
        "Identity matrix will be used",
        settings.matrix_method == Settings::MatrixMethod::Custom,
        [&]() {
            for ( int i = 0; i < 3; i++ )
                for ( int j = 0; j < 3; j++ )
                    settings.custom_matrix[i][j] = custom_matrix[i * 3 + j];
        },
        [&]() {
            for ( int i = 0; i < 3; i++ )
                for ( int j = 0; j < 3; j++ )
                    settings.custom_matrix[i][j] = i == j ? 1.0f : 0.0f;
        } );

    auto crop_box = arg_parser["crop-box"].as_vec<int>();
    if ( crop_box.size() == 4 )
    {
        for ( size_t i = 0; i < 4; i++ )
            settings.crop_box[i] = crop_box[i];
    }

    std::string crop_mode = arg_parser["crop-mode"].get();

    if ( crop_mode == "off" )
    {
        settings.crop_mode = Settings::CropMode::Off;
    }
    else if ( crop_mode == "soft" )
    {
        settings.crop_mode = Settings::CropMode::Soft;
    }
    else if ( crop_mode == "hard" )
    {
        settings.crop_mode = Settings::CropMode::Hard;
    }
    else
    {
        status = Status::ConfigurationError;
        last_error_message =
            "Unsupported cropping mode: '" + crop_mode +
            "'. The following modes are supported: off, soft, hard.";
        return false;
    }

    auto chromatic_aberration =
        arg_parser["chromatic-aberration"].as_vec<float>();
    if ( chromatic_aberration.size() == 2 )
    {
        for ( size_t i = 0; i < 2; i++ )
            settings.chromatic_aberration[i] =
                static_cast<float>( chromatic_aberration[i] );
    }

    std::string demosaic_algorithm = arg_parser["demosaic"].get();
    static std::set<std::string> demosaic_algorithms = { "linear", "VNG", "PPG",
                                                         "AHD",    "DCB", "DHT",
                                                         "AAHD" };

    if ( demosaic_algorithms.count( demosaic_algorithm ) != 1 )
    {
        status = Status::ConfigurationError;
        last_error_message =
            "Unsupported demosaicing algorithm: '" + demosaic_algorithm +
            "'. The following algorithms are supported: " +
            OIIO::Strutil::join( demosaic_algorithms, ", " ) + ".";
        return false;
    }
    else
    {
        settings.demosaic_algorithm = demosaic_algorithm;
    }

    settings.custom_camera_make  = arg_parser["custom-camera-make"].get();
    settings.custom_camera_model = arg_parser["custom-camera-model"].get();

    settings.headroom    = arg_parser["headroom"].get<float>();
    settings.auto_bright = arg_parser["auto-bright"].get<int>();
    settings.adjust_maximum_threshold =
        arg_parser["adjust-maximum-threshold"].get<float>();
    settings.black_level      = arg_parser["black-level"].get<int>();
    settings.saturation_level = arg_parser["saturation-level"].get<int>();
    settings.half_size        = arg_parser["half-size"].get<int>();
    settings.highlight_mode   = arg_parser["highlight-mode"].get<int>();
    settings.flip             = arg_parser["flip"].get<int>();

    settings.scale             = arg_parser["scale"].get<float>();
    settings.denoise_threshold = arg_parser["denoise-threshold"].get<float>();

    settings.compression = arg_parser["compression"].get();

    settings.overwrite        = arg_parser["overwrite"].get<int>();
    settings.create_dirs      = arg_parser["create-dirs"].get<int>();
    settings.output_dir       = arg_parser["output-dir"].get();
    settings.use_timing       = arg_parser["use-timing"].get<int>();
    settings.disable_cache    = arg_parser["disable-cache"].get<int>();
    settings.disable_exiftool = arg_parser["disable-exiftool"].get<int>();
    settings.keep_diagnostic_attributes =
        arg_parser["keep-diagnostic-attributes"].get<int>();
    settings.bad_pixels_path = arg_parser["bad-pixels-path"].get();

#if ( RTA_ENABLE_LENSFUN )
    std::string lens_correction = arg_parser["lens-correction"].get();
    settings.require_lens_correction =
        arg_parser["require-lens-correction"].get<int>();
    settings.custom_lens_make  = arg_parser["custom-lens-make"].get();
    settings.custom_lens_model = arg_parser["custom-lens-model"].get();
    settings.custom_aperture   = arg_parser["custom-aperture"].get<float>();
    settings.custom_focal_length =
        arg_parser["custom-focal-length"].get<float>();
    settings.custom_focus_distance =
        arg_parser["custom-focus-distance"].get<float>();

    for ( const char &c: lens_correction )
    {
        switch ( c )
        {
            case 'c':
                settings.lens_correction_types |=
                    Settings::LensCorrectionType::Aberration;
                break;
            case 'd':
                settings.lens_correction_types |=
                    Settings::LensCorrectionType::Distortion;
                break;
            case 'v':
                settings.lens_correction_types |=
                    Settings::LensCorrectionType::Vignetting;
                break;
            case 'a':
                settings.lens_correction_types |=
                    Settings::LensCorrectionType::Aberration;
                settings.lens_correction_types |=
                    Settings::LensCorrectionType::Distortion;
                settings.lens_correction_types |=
                    Settings::LensCorrectionType::Vignetting;
                break;
            default:
                status = Status::ConfigurationError;
                last_error_message =
                    std::string( "Unknown lens correction mode '" ) + c + "'.";
                return false;
        }
    }
#endif // ( RTA_ENABLE_LENSFUN )

    return true;
}

std::vector<std::string> ImageConverter::get_supported_formats() const
{
    const auto &result = supported_raw_extensions();
    return std::vector<std::string>( result.begin(), result.end() );
}

std::vector<std::string> ImageConverter::get_supported_illuminants() const
{
    std::vector<std::string> result;

    result.push_back( "Day-light (e.g., D60, D6025)" );
    result.push_back( "Blackbody (e.g., 3200K)" );

    rta::core::SpectralSolver solver( settings.database_directories );
    auto                      files = solver.collect_data_files( "illuminant" );
    for ( auto &file: files )
    {
        core::SpectralData data;
        if ( data.load( file, false ) )
        {
            result.push_back( data.type );
        }
    }

    return result;
}

/// Combine the make and model strings together, unless they are the same,
/// or the model name starts with the make followed by a whitespace.
/// "Canon" + "Canon R5" = "Canon R5"
/// "Canon R5" + "Canon R5" = "Canon R5"
/// "Canon" + "Canon_R5" = "Canon Canon_R5"
std::string
combine_make_model( const std::string &make, const std::string &model )
{
    bool has_prefix = true;

    if ( make.length() <= model.length() )
    {
        size_t i;
        for ( i = 0; i < make.length(); i++ )
        {
            if ( std::tolower( make[i] ) != std::tolower( model[i] ) )
            {
                has_prefix = false;
                break;
            }
        }
        if ( has_prefix && ( i < model.length() ) )
        {
            has_prefix = model[i] == ' ';
        }
    }
    else
    {
        has_prefix = false;
    }

    if ( has_prefix )
        return model;
    else
        return make + " " + model;
}

std::vector<std::string> ImageConverter::get_supported_cameras() const
{
    std::vector<std::string> result;

    rta::core::SpectralSolver solver( settings.database_directories );
    auto                      files = solver.collect_data_files( "camera" );
    for ( auto &file: files )
    {
        core::SpectralData data;
        if ( data.load( file, false ) )
        {
            std::string name =
                combine_make_model( data.manufacturer, data.model );
            result.push_back( name );
        }
    }

    std::map<std::string, std::string> make_aliases;
    std::map<
        std::string,
        std::map<std::string, std::pair<std::string, std::string>>>
        model_aliases;
    if ( solver.collect_aliases( "camera", make_aliases, model_aliases ) )
    {
        std::vector<std::string> parsed_aliases;
        for ( auto &[src_make, src_models]: model_aliases )
        {
            for ( auto &[src_model, dst]: src_models )
            {
                const std::string &dst_make  = dst.first;
                const std::string &dst_model = dst.second;
                const std::string  dst_make_model =
                    combine_make_model( dst_make, dst_model );
                const std::string src_make_model =
                    combine_make_model( src_make, src_model );

                if ( std::find(
                         result.begin(), result.end(), dst_make_model ) !=
                     result.end() )
                {
                    const std::string entry =
                        src_make_model + " (alias for " + dst_make_model + ")";
                    parsed_aliases.push_back( entry );
                }
                else
                {
                    std::cerr << "Warning: the alias " << src_make_model
                              << " points to a missing camera "
                              << dst_make_model << std::endl;
                }
            }
        }

        result.insert(
            result.end(), parsed_aliases.begin(), parsed_aliases.end() );
    }

    std::sort( result.begin(), result.end() );

    return result;
}

/// Normalise the metadata in the cases where the OIIO attribute name
/// doesn't match the standard OpenEXR and/or ACES Container attribute name.
/// We only check the attribute names which are set by the raw input plugin.
///
/// @param spec ImageSpec to modify
void fix_metadata( OIIO::ImageSpec &spec )
{
    const std::map<std::string, std::string> standard_mapping = {
        { "Make", "cameraMake" },
        { "Model", "cameraModel" },
        { "FNumber", "aperture" }
    };

    for ( auto mapping_pair: standard_mapping )
    {
        auto &src_name = mapping_pair.first;
        auto &dst_name = mapping_pair.second;

        auto src_attribute = spec.find_attribute( src_name );
        auto dst_attribute = spec.find_attribute( dst_name );

        if ( dst_attribute == nullptr && src_attribute != nullptr )
        {
            // The attribute name is immutable. Create a copy with a different
            // name and delete the original.
            OIIO::ParamValue pv(
                dst_name,
                src_attribute->type(),
                src_attribute->nvalues(),
                src_attribute->interp(),
                src_attribute->data() );
            spec.extra_attribs.add_or_replace( pv );
            spec.extra_attribs.remove( src_name );
        }
    }
}

bool fetch_missing_metadata(
    const std::string              &input_path,
    const ImageConverter::Settings &settings,
    OIIO::ImageSpec                &spec,
    std::string                    &error_message )
{
    if ( settings.disable_exiftool )
        return true;

    std::set<std::string> required_keys_to_check;
    std::set<std::string> optional_keys_to_check;

    // The camera name is only needed to look up spectral or lens data. The auto
    // matrix method does not require it, as it falls back to the metadata method
    // for unknown cameras.
    bool is_camera_required =
        settings.WB_method == ImageConverter::Settings::WBMethod::Illuminant ||
        settings.matrix_method ==
            ImageConverter::Settings::MatrixMethod::Spectral ||
        ( settings.require_lens_correction &&
          settings.lens_correction_types !=
              ImageConverter::Settings::LensCorrectionType::None );
    std::set<std::string> &camera_keys_to_check =
        is_camera_required ? required_keys_to_check : optional_keys_to_check;

    if ( settings.custom_camera_make.empty() )
        camera_keys_to_check.insert( "cameraMake" );
    if ( settings.custom_camera_model.empty() )
        camera_keys_to_check.insert( "cameraModel" );

#if ( RTA_ENABLE_LENSFUN )
    if ( settings.lens_correction_types !=
         ImageConverter::Settings::LensCorrectionType::None )
    {
        std::set<std::string> &keys_to_check = settings.require_lens_correction
                                                   ? required_keys_to_check
                                                   : optional_keys_to_check;

        if ( settings.custom_lens_model.empty() )
            keys_to_check.insert( "lensModel" );

        if ( settings.custom_focal_length == 0.0f )
            keys_to_check.insert( "focalLength" );

        if ( settings.lens_correction_types &&
             ImageConverter::Settings::LensCorrectionType::Vignetting )
        {
            if ( settings.custom_aperture == 0.0f )
                keys_to_check.insert( "aperture" );

            // Focus distance should always be treated as optional as it is
            // rarely available.
            if ( settings.custom_focus_distance == 0.0f )
                optional_keys_to_check.insert( "focus" );
        }
    }
#endif // ( RTA_ENABLE_LENSFUN )
    std::vector<std::string> required_keys_to_fetch;
    std::vector<std::string> all_keys_to_fetch;

    for ( auto &key: required_keys_to_check )
    {
        auto attribute = spec.find_attribute( key );
        if ( attribute == nullptr )
        {
            required_keys_to_fetch.push_back( key );
            all_keys_to_fetch.push_back( key );
            continue;
        }
    }

    for ( auto &key: optional_keys_to_check )
    {
        auto attribute = spec.find_attribute( key );
        if ( attribute == nullptr )
        {
            all_keys_to_fetch.push_back( key );
            continue;
        }
    }

    if ( all_keys_to_fetch.empty() )
        return true;

    bool result = exiftool::fetch_metadata(
        spec, input_path, all_keys_to_fetch, error_message );

    // If exiftool failed but all required metadata is already present,
    // return success.
    if ( !result )
        result = required_keys_to_fetch.empty();
    return result;
}

template <typename T>
bool fetch_lens_parameter(
    T                     &parameter,
    const OIIO::ImageSpec &spec,
    const std::string     &attribute_name,
    const std::string     &property_name,
    std::string           &error_message )
{
    if ( parameter == T() )
    {
        if constexpr ( std::is_same<T, float>::value )
            parameter = spec.get_float_attribute( attribute_name );
        else
            parameter = spec.get_string_attribute( attribute_name );

        if ( parameter == T() )
        {
            error_message =
                "Missing the " + property_name + " in the file metadata.";
            return false;
        }
    }
    return true;
}

bool ImageConverter::apply_lens_correction(
    OIIO::ImageBuf &dst, const OIIO::ImageBuf &src )
{
    if ( settings.verbosity > 0 )
        std::cerr << "Applying lens correction" << std::endl;

    UsageTimerWrapper usage_timer(
        src.name(), "applying lens correction", settings.use_timing );

    if ( settings.lens_correction_types ==
         ImageConverter::Settings::LensCorrectionType::None )
    {
        // No correction requested, copy the source to destination if needed.
        dst.copy( src );
    }
    else
    {
#if ( RTA_ENABLE_LENSFUN )
        auto &src_spec = src.spec();

        std::string camera_make = settings.custom_camera_make;
        if ( !fetch_lens_parameter(
                 camera_make,
                 src_spec,
                 "cameraMake",
                 "camera manufacturer name",
                 last_error_message ) )
        {
            status = Status::LensCorrectionError;
            return false;
        }

        std::string camera_model = settings.custom_camera_model;
        if ( !fetch_lens_parameter(
                 camera_model,
                 src_spec,
                 "cameraModel",
                 "camera model name",
                 last_error_message ) )
        {
            status = Status::LensCorrectionError;
            return false;
        }

        std::string lens_make = settings.custom_lens_make;
        // Do not fail if the lens make is missing. We can work around that.
        fetch_lens_parameter(
            lens_make,
            src_spec,
            "lensMake",
            "lens manufacturer name",
            last_error_message );

        std::string lens_model = settings.custom_lens_model;
        if ( !fetch_lens_parameter(
                 lens_model,
                 src_spec,
                 "lensModel",
                 "lens model name",
                 last_error_message ) )
        {
            status = Status::LensCorrectionError;
            return false;
        }

        float focal_length = settings.custom_focal_length;
        if ( !fetch_lens_parameter(
                 focal_length,
                 src_spec,
                 "focalLength",
                 "focal length value",
                 last_error_message ) )
        {
            status = Status::LensCorrectionError;
            return false;
        }

        float aperture       = 0.0f;
        float focus_distance = 0.0f;

        if ( settings.lens_correction_types &&
             ImageConverter::Settings::LensCorrectionType::Vignetting )
        {
            aperture = settings.custom_aperture;
            if ( !fetch_lens_parameter(
                     aperture,
                     src_spec,
                     "aperture",
                     "aperture value",
                     last_error_message ) )
            {
                status = Status::LensCorrectionError;
                return false;
            }

            // Do not fail if the focus distance is missing. Not many raw files
            // have this information, nor many lens vignette models account for
            // that.
            focus_distance = settings.custom_focus_distance;
            fetch_lens_parameter(
                focus_distance,
                src_spec,
                "focus",
                "focus distance value",
                last_error_message );
        }

        const OIIO::ImageBuf *src_ptr = &src;

        if ( settings.lens_correction_types &&
             ImageConverter::Settings::LensCorrectionType::Vignetting )
        {
            if ( !apply_vignette_map(
                     dst,
                     *src_ptr,
                     camera_make,
                     camera_model,
                     lens_make,
                     lens_model,
                     focal_length,
                     aperture,
                     focus_distance,
                     settings.verbosity,
                     settings.disable_cache,
                     last_error_message ) )
            {
                status = Status::LensCorrectionError;
                return false;
            }

            if ( &dst != src_ptr )
            {
                dst.specmod().extra_attribs.merge( src.spec().extra_attribs );
                src_ptr = &dst;
            }
        }

        if ( settings.lens_correction_types &&
             ImageConverter::Settings::LensCorrectionType::Aberration )
        {
            if ( !apply_aberration_map(
                     dst,
                     *src_ptr,
                     camera_make,
                     camera_model,
                     lens_make,
                     lens_model,
                     focal_length,
                     settings.verbosity,
                     settings.disable_cache,
                     last_error_message ) )
            {
                status = Status::LensCorrectionError;
                return false;
            }

            if ( &dst != src_ptr )
            {
                dst.specmod().extra_attribs.merge( src.spec().extra_attribs );
                src_ptr = &dst;
            }
        }

        if ( settings.lens_correction_types &&
             ImageConverter::Settings::LensCorrectionType::Distortion )
        {
            if ( !apply_distortion_map(
                     dst,
                     *src_ptr,
                     camera_make,
                     camera_model,
                     lens_make,
                     lens_model,
                     focal_length,
                     settings.verbosity,
                     settings.disable_cache,
                     last_error_message ) )
            {
                status = Status::LensCorrectionError;
                return false;
            }

            if ( &dst != src_ptr )
            {
                dst.specmod().extra_attribs.merge( src.spec().extra_attribs );
            }
        }
#else
        dst.copy( src );
        last_error_message =
            "The rawtoaces tool/library has been built without lensfun "
            "support. Lens correction is not available.";
        status = Status::LensCorrectionError;
        return false;
#endif // ( RTA_ENABLE_LENSFUN )
    }

    return true;
}

bool ImageConverter::configure(
    const std::string &input_filename, OIIO::ParamValueList &options )
{
    if ( settings.verbosity > 0 )
        std::cerr << "Configuring transform for: '" << input_filename << "'."
                  << std::endl;
    UsageTimerWrapper usage_timer(
        input_filename, "configuring reader", settings.use_timing );

    options["raw:ColorSpace"]    = "XYZ";
    options["raw:use_camera_wb"] = 0;
    options["raw:use_auto_wb"]   = 0;

    OIIO::ImageSpec temp_spec;
    temp_spec.extra_attribs = options;

    OIIO::ImageSpec image_spec;
    auto image_input = OIIO::ImageInput::create( "raw", false, &temp_spec );
    bool result = image_input->open( input_filename, image_spec, temp_spec );
    if ( !result )
    {
        status             = Status::ConfigurationError;
        last_error_message = std::string( "Failed to open image file: " ) +
                             input_filename +
                             ". Error: " + image_input->geterror();
        return false;
    }

    fix_metadata( image_spec );
    std::string fetch_error_message;
    result = fetch_missing_metadata(
        input_filename, settings, image_spec, fetch_error_message );
    if ( !result )
    {
        status             = Status::ConfigurationError;
        last_error_message = fetch_error_message;
        return false;
    }
    if ( !fetch_error_message.empty() )
    {
        std::cerr << "Warning: Failed to fetch the metadata missing in the "
                  << "file. " << fetch_error_message << std::endl;
    }

    // Delegate to the ImageSpec overload, which is responsible for
    // setting the appropriate status (both success and error cases).
    return configure( image_spec, options );
}

// TODO:
// Removed options comparing to v1.1:
// -P - bad pixels
// -K - dark frame
// -j - fuji-rotate
// -m - median filter
// -f - four-colour RGB
// -T - print Libraw-supported cameras
// -F - use big file
// -E - mmap-ed IO
// -s - image index in the file
// -G - green_matching() filter

bool ImageConverter::configure(
    const OIIO::ImageSpec &image_spec, OIIO::ParamValueList &options )
{
    // Do not carry the multipliers over from the previous image. They are only
    // set below if known for this one.
    _wb_multipliers.clear();

    options["raw:use_camera_wb"] = 0;
    options["raw:use_auto_wb"]   = 0;

    options["raw:auto_bright"]        = (int)settings.auto_bright;
    options["raw:adjust_maximum_thr"] = settings.adjust_maximum_threshold;
    options["raw:user_black"]         = settings.black_level;
    options["raw:user_sat"]           = settings.saturation_level;
    options["raw:half_size"]          = (int)settings.half_size;
    options["raw:user_flip"]          = settings.flip;
    options["raw:HighlightMode"]      = settings.highlight_mode;
    options["raw:Demosaic"]           = settings.demosaic_algorithm;
    options["raw:threshold"]          = settings.denoise_threshold;
    options["raw:bad_pixels"]         = settings.bad_pixels_path;

    if ( settings.crop_box[2] != 0 && settings.crop_box[3] != 0 )
    {
        options.attribute(
            "raw:cropbox",
            OIIO::TypeDesc( OIIO::TypeDesc::INT, 4 ),
            settings.crop_box );
    }

    if ( settings.chromatic_aberration[0] != 1.0f ||
         settings.chromatic_aberration[1] != 1.0f )
    {
        options.attribute(
            "raw:aber",
            OIIO::TypeDesc( OIIO::TypeDesc::FLOAT, 2 ),
            settings.chromatic_aberration );
    }

    bool is_DNG                = false;
    auto dng_version_attribute = image_spec.find_attribute(
        "raw:dng:version", OIIO::TypeDesc( OIIO::TypeDesc::INT ) );
    if ( dng_version_attribute )
    {
        is_DNG = dng_version_attribute->get_int() > 0;
    }

    bool require_spectral =
        settings.WB_method == Settings::WBMethod::Illuminant ||
        settings.matrix_method == Settings::MatrixMethod::Spectral;
    if ( require_spectral ||
         settings.matrix_method == Settings::MatrixMethod::Auto )
    {
        std::string error_message;
        if ( !update_database_directories(
                 settings.database_directories, error_message ) )
        {
            if ( require_spectral )
            {
                status             = Status::DatabaseNotFound;
                last_error_message = error_message;
                return false;
            }
            else
            {
                std::cerr << "Warning: " << error_message << std::endl;
            }
        }
    }

    switch ( settings.WB_method )
    {
        case Settings::WBMethod::Metadata: {
            float custom_WB[4];

            auto camera_multiplier_attribute = image_spec.find_attribute(
                "raw:cam_mul", OIIO::TypeDesc( OIIO::TypeDesc::FLOAT, 4 ) );
            if ( camera_multiplier_attribute )
            {
                for ( int i = 0; i < 4; i++ )
                {
                    custom_WB[i] =
                        camera_multiplier_attribute->get_float_indexed( i );
                }

                options.attribute(
                    "raw:user_mul",
                    OIIO::TypeDesc( OIIO::TypeDesc::FLOAT, 4 ),
                    custom_WB );

                _wb_multipliers.resize( 4 );
                for ( size_t i = 0; i < 4; i++ )
                    _wb_multipliers[i] = static_cast<double>( custom_WB[i] );
            }
            break;
        }
        case Settings::WBMethod::Illuminant:
            // No configuration is required at this stage.
            break;
        case Settings::WBMethod::Box: {
            bool is_empty_box = settings.WB_box[2] == 0 ||
                                settings.WB_box[3] == 0;

            options["raw:use_auto_wb"] = 1;

            if ( !is_empty_box )
            {
                int32_t WB_box[4];
                for ( int i = 0; i < 4; i++ )
                {
                    WB_box[i] = settings.WB_box[i];
                }
                options.attribute(
                    "raw:greybox",
                    OIIO::TypeDesc( OIIO::TypeDesc::INT, 4 ),
                    WB_box );
            }
            break;
        }
        case Settings::WBMethod::Custom:
            options.attribute(
                "raw:user_mul",
                OIIO::TypeDesc( OIIO::TypeDesc::FLOAT, 4 ),
                settings.custom_WB );

            _wb_multipliers.resize( 4 );
            for ( size_t i = 0; i < 4; i++ )
                _wb_multipliers[i] =
                    static_cast<double>( settings.custom_WB[i] );
            break;

        default:
            status = Status::ConfigurationError;
            last_error_message =
                "White balancing method has not been configured properly";
            return false;
    }

    Settings::MatrixMethod matrix_method = settings.matrix_method;
    if ( settings.matrix_method == Settings::MatrixMethod::Auto )
    {
        core::SpectralSolver solver( settings.database_directories );
        std::string          temp_error_msg;
        CameraIdentifier     camera_identifier =
            get_camera_identifier( image_spec, settings, temp_error_msg );

        if ( !camera_identifier.is_empty() )
        {
            if ( solver.find_camera(
                     camera_identifier.make, camera_identifier.model ) )
            {
                matrix_method = Settings::MatrixMethod::Spectral;
            }
            else
            {
                matrix_method = Settings::MatrixMethod::Metadata;
                std::cerr << "Info: Falling back to metadata matrix method "
                          << "because no spectral data was found for camera "
                          << static_cast<std::string>( camera_identifier )
                          << std::endl;
            }
        }
        else
        {
            matrix_method = Settings::MatrixMethod::Metadata;
            std::cerr << "Info: Falling back to metadata matrix method. "
                      << temp_error_msg << std::endl;
        }
    }

    switch ( matrix_method )
    {
        case Settings::MatrixMethod::Spectral:
            options["raw:ColorSpace"]        = "raw";
            options["raw:use_camera_matrix"] = 0;
            break;
        case Settings::MatrixMethod::Metadata:
            if ( is_DNG )
            {
                options["raw:ColorSpace"]        = "raw";
                options["raw:use_camera_matrix"] = 0;
            }
            else
            {
                options["raw:ColorSpace"]        = "XYZ";
                options["raw:use_camera_matrix"] = 3;
            }
            break;
        case Settings::MatrixMethod::Adobe:
            options["raw:ColorSpace"]        = "XYZ";
            options["raw:use_camera_matrix"] = 1;
            break;
        case Settings::MatrixMethod::Custom:
            options["raw:ColorSpace"]        = "raw";
            options["raw:use_camera_matrix"] = 0;
            break;
        default:
            status = Status::ConfigurationError;
            last_error_message =
                "Matrix method has not been configured properly";
            return false;
    }

    bool is_spectral_white_balance =
        settings.WB_method == Settings::WBMethod::Illuminant;
    bool is_spectral_matrix = matrix_method == Settings::MatrixMethod::Spectral;

    if ( is_spectral_white_balance || is_spectral_matrix )
    {
        // The illuminant setting only applies to the illuminant white balancing
        // method. The other methods find the illuminant which matches the white
        // balancing multipliers.
        Settings spectral_settings = settings;
        if ( !is_spectral_white_balance )
            spectral_settings.illuminant.clear();

        std::string found_illuminant;
        std::string error_msg;
        if ( !prepare_transform_spectral(
                 image_spec,
                 spectral_settings,
                 _wb_multipliers,
                 _transform_matrix,
                 found_illuminant,
                 error_msg ) )
        {
            status             = Status::ConfigurationError;
            last_error_message = error_msg.empty()
                                     ? "Colour space transform has not been "
                                       "configured properly (spectral mode)"
                                     : error_msg;
            return false;
        }

        options[attributes::FoundIlluminant] = found_illuminant;

        if ( is_spectral_white_balance )
        {
            if ( const auto custom_WB =
                     make_raw_user_multipliers( _wb_multipliers ) )
            {
                options.attribute(
                    "raw:user_mul",
                    OIIO::TypeDesc( OIIO::TypeDesc::FLOAT, 4 ),
                    custom_WB->data() );
            }
        }
    }

    switch ( matrix_method )
    {
        case Settings::MatrixMethod::Spectral:
            // prepare_transform_spectral() has already been called above.
            // Fill in the legacy matrices.
            _idt_matrix = _transform_matrix;
            _cat_matrix.resize( 0 );
            break;

        case Settings::MatrixMethod::Metadata:
            if ( is_DNG )
            {
                std::string error_msg;
                if ( !prepare_transform_DNG(
                         image_spec,
                         settings,
                         _wb_multipliers,
                         _idt_matrix,
                         _cat_matrix,
                         error_msg ) )
                {
                    status = Status::ConfigurationError;
                    last_error_message =
                        error_msg.empty()
                            ? "Colour space transform has not been configured "
                              "properly (metadata mode)"
                            : error_msg;
                    return false;
                }

                _transform_matrix = _idt_matrix;
            }
            else
            {
                prepare_transform_nonDNG( _transform_matrix, _cat_matrix );
                _idt_matrix.resize( 0 );
            }
            break;

        case Settings::MatrixMethod::Adobe:
            prepare_transform_nonDNG( _transform_matrix, _cat_matrix );
            _idt_matrix.resize( 0 );
            break;

        case Settings::MatrixMethod::Custom:
            _transform_matrix.resize( 3 );
            for ( size_t i = 0; i < 3; i++ )
            {
                _transform_matrix[i].resize( 3 );
                for ( size_t j = 0; j < 3; j++ )
                {
                    _transform_matrix[i][j] =
                        static_cast<double>( settings.custom_matrix[i][j] );
                }
            }

            _idt_matrix = _transform_matrix;
            _cat_matrix.resize( 0 );
            break;

        default:
            status = Status::ConfigurationError;
            last_error_message =
                "Matrix method has not been configured properly";
            return false;
    }

    if ( settings.verbosity > 1 )
    {
        std::cerr << "Configuration:" << std::endl;

        std::cerr << "  WB method: ";
        switch ( settings.WB_method )
        {
            case Settings::WBMethod::Metadata: std::cerr << "metadata"; break;
            case Settings::WBMethod::Illuminant:
                std::cerr << "illuminant";
                break;
            case Settings::WBMethod::Box: std::cerr << "box"; break;
            case Settings::WBMethod::Custom: std::cerr << "custom"; break;
        }
        std::cerr << std::endl;

        std::cerr << "  Matrix method: ";
        switch ( settings.matrix_method )
        {
            case Settings::MatrixMethod::Auto: std::cerr << "auto"; break;
            case Settings::MatrixMethod::Spectral:
                std::cerr << "spectral";
                break;
            case Settings::MatrixMethod::Metadata:
                std::cerr << "metadata";
                break;
            case Settings::MatrixMethod::Adobe: std::cerr << "Adobe"; break;
            case Settings::MatrixMethod::Custom: std::cerr << "custom"; break;
        }
        std::cerr << std::endl;

        if ( !settings.illuminant.empty() )
        {
            std::cerr << "  Illuminant: " << settings.illuminant << std::endl;
        }

        if ( !settings.custom_camera_make.empty() ||
             !settings.custom_camera_model.empty() )
        {
            std::cerr << "  Camera override: " << settings.custom_camera_make
                      << " / " << settings.custom_camera_model << std::endl;
        }

        if ( settings.WB_method == Settings::WBMethod::Box )
        {
            std::cerr << "  WB box: [" << settings.WB_box[0] << ", "
                      << settings.WB_box[1] << ", " << settings.WB_box[2]
                      << ", " << settings.WB_box[3] << "]" << std::endl;
        }

        if ( settings.WB_method == Settings::WBMethod::Custom )
        {
            std::cerr << "  Custom WB: [" << settings.custom_WB[0] << ", "
                      << settings.custom_WB[1] << ", " << settings.custom_WB[2]
                      << ", " << settings.custom_WB[3] << "]" << std::endl;
        }

        if ( settings.matrix_method == Settings::MatrixMethod::Custom )
        {
            std::cerr << "  Custom matrix:" << std::endl;
            for ( int i = 0; i < 3; i++ )
            {
                std::cerr << "    [" << settings.custom_matrix[i][0] << " "
                          << settings.custom_matrix[i][1] << " "
                          << settings.custom_matrix[i][2] << "]" << std::endl;
            }
        }

        std::cerr << "  Crop mode: ";
        switch ( settings.crop_mode )
        {
            case Settings::CropMode::Off: std::cerr << "off"; break;
            case Settings::CropMode::Soft: std::cerr << "soft"; break;
            case Settings::CropMode::Hard: std::cerr << "hard"; break;
        }
        std::cerr << std::endl;

        if ( settings.crop_box[2] > 0 && settings.crop_box[3] > 0 )
        {
            std::cerr << "  Crop box: ["
                      << OIIO::Strutil::join( settings.crop_box, ", " ) << "]"
                      << std::endl;
        }

        std::cerr << "  Demosaic: " << settings.demosaic_algorithm << std::endl;
        std::cerr << "  Headroom: " << settings.headroom << std::endl;
        std::cerr << "  Scale: " << settings.scale << std::endl;

        std::cerr << "  Lens correction: ";
        bool has_correction = false;
        if ( settings.lens_correction_types &&
             rta::util::ImageConverter::Settings::LensCorrectionType::
                 Aberration )
        {
            std::cerr << "aberration";
            has_correction = true;
        }
        if ( settings.lens_correction_types &&
             rta::util::ImageConverter::Settings::LensCorrectionType::
                 Distortion )
        {
            if ( has_correction )
                std::cerr << ", ";
            std::cerr << "distortion";
            has_correction = true;
        }
        if ( settings.lens_correction_types &&
             rta::util::ImageConverter::Settings::LensCorrectionType::
                 Vignetting )
        {
            if ( has_correction )
                std::cerr << ", ";
            std::cerr << "vignetting";
            has_correction = true;
        }
        if ( !has_correction )
        {
            std::cerr << "<none>";
        }
        std::cerr << std::endl;
        if ( has_correction )
        {
            std::cerr << "  Require lens correction: "
                      << ( settings.require_lens_correction ? "true" : "false" )
                      << std::endl;

            if ( !settings.custom_lens_make.empty() ||
                 !settings.custom_lens_model.empty() )
            {
                std::cerr << "  Lens override: " << settings.custom_lens_make
                          << " / " << settings.custom_lens_model << std::endl;
            }

            if ( settings.custom_aperture != 0.0f )
            {
                std::cerr << "  Aperture override: " << settings.custom_aperture
                          << std::endl;
            }

            if ( settings.custom_focal_length != 0.0f )
            {
                std::cerr << "  Focal length override: "
                          << settings.custom_focal_length << std::endl;
            }

            if ( settings.custom_focus_distance != 0.0f )
            {
                std::cerr << "  Focus distance override: "
                          << settings.custom_focus_distance << std::endl;
            }
        }

        std::cerr << "  Output dir: "
                  << ( settings.output_dir.empty() ? "<same as input>"
                                                   : settings.output_dir )
                  << std::endl;
        std::cerr << "  Overwrite: " << ( settings.overwrite ? "yes" : "no" )
                  << std::endl;
        std::cerr << "  Create dirs: "
                  << ( settings.create_dirs ? "yes" : "no" ) << std::endl;
        std::cerr << "  Verbosity: " << settings.verbosity << std::endl;
    }

    status = Status::Success;
    return true;
}

bool ImageConverter::load_image(
    const std::string          &path,
    const OIIO::ParamValueList &hints,
    OIIO::ImageBuf             &buffer,
    OIIO::TypeDesc              data_type )
{
    if ( settings.verbosity > 0 )
        std::cerr << "Loading image: '" << path << "'." << std::endl;

    UsageTimerWrapper usage_timer( path, "reading image", settings.use_timing );

    OIIO::ImageSpec image_spec;
    image_spec.extra_attribs = hints;
    buffer = OIIO::ImageBuf( path, 0, 0, nullptr, &image_spec, nullptr );

    bool result = buffer.read( 0, 0, 0, buffer.nchannels(), true, data_type );
    if ( !result )
    {
        status             = Status::ReadError;
        last_error_message = "Failed to read image file: " + path;
        return false;
    }

    fix_metadata( buffer.specmod() );

    std::string fetch_error_message;
    result = fetch_missing_metadata(
        path, settings, buffer.specmod(), fetch_error_message );
    if ( !result )
    {
        status = Status::ConfigurationError;
        last_error_message =
            "Failed to read image file: " + path + ". " + fetch_error_message;
        return false;
    }

    if ( _wb_multipliers.size() == 3 )
    {
        float mults[3];
        mults[0] = (float)_wb_multipliers[0];
        mults[1] = (float)_wb_multipliers[1];
        mults[2] = (float)_wb_multipliers[2];

        buffer.specmod().attribute(
            attributes::AppliedWhiteBalance, OIIO::TypeVector, mults );
    }
    else if ( _wb_multipliers.size() == 4 )
    {
        float mults[4];
        mults[0] = (float)_wb_multipliers[0];
        mults[1] = (float)_wb_multipliers[1];
        mults[2] = (float)_wb_multipliers[2];
        mults[3] = (float)_wb_multipliers[3];

        // The OpenEXR writer skips 4-component vectors, so use an array.
        buffer.specmod().attribute(
            attributes::AppliedWhiteBalance,
            OIIO::TypeDesc( OIIO::TypeDesc::FLOAT, 4 ),
            mults );
    }

    std::string found_illuminant =
        hints.get_string( attributes::FoundIlluminant );
    if ( !found_illuminant.empty() )
    {
        buffer.specmod()[attributes::FoundIlluminant] = found_illuminant;
    }

    status = Status::Success;
    return true;
}

bool apply_matrix(
    const std::vector<std::vector<double>> &matrix,
    OIIO::ImageBuf                         &dst,
    const OIIO::ImageBuf                   &src,
    std::string                            &error_message )
{
    if ( src.spec().find_attribute( attributes::AppliedColourTransformMatrix ) )
    {
        error_message = "Colour transform matrix has already been applied.";
        return false;
    }

    float M[4][4];

    size_t num_rows = matrix.size();

    if ( num_rows )
    {
        size_t num_columns = matrix[0].size();

        for ( size_t i = 0; i < num_rows; i++ )
        {
            for ( size_t j = 0; j < num_columns; j++ )
            {
                M[j][i] = static_cast<float>( matrix[i][j] );
            }

            for ( size_t j = num_columns; j < 4; j++ )
                M[j][i] = 0;
        }

        for ( size_t i = num_rows; i < 4; i++ )
        {
            for ( size_t j = 0; j < num_columns; j++ )
                M[j][i] = 0;
            for ( size_t j = num_columns; j < 4; j++ )
                M[j][i] = 1;
        }
    }

    bool result =
        OIIO::ImageBufAlgo::colormatrixtransform( dst, src, M, false );
    if ( result )
    {
        dst.specmod().attribute(
            attributes::AppliedColourTransformMatrix, OIIO::TypeMatrix44, M );
    }
    else
    {
        error_message = OIIO::geterror();
    }
    return result;
}

bool ImageConverter::apply_matrix(
    OIIO::ImageBuf &dst, const OIIO::ImageBuf &src, OIIO::ROI /* roi */ )
{
    return apply_matrix( dst, src );
}

bool ImageConverter::apply_matrix(
    OIIO::ImageBuf &dst, const OIIO::ImageBuf &src )
{
    if ( settings.verbosity > 0 )
        std::cerr << "Applying transform matrix" << std::endl;

    UsageTimerWrapper usage_timer(
        src.name(), "applying matrix", settings.use_timing );

    bool success = true;

    if ( _transform_matrix.size() )
    {
        std::string error_message;
        success = rta::util::apply_matrix(
            _transform_matrix, dst, src, error_message );
        if ( !success )
        {
            status = Status::MatrixApplicationError;
            last_error_message =
                "Failed to apply the colour transform matrix. " + error_message;
            return false;
        }
    }

    status = Status::Success;
    return success;
}

bool ImageConverter::apply_scale(
    OIIO::ImageBuf &dst, const OIIO::ImageBuf &src, OIIO::ROI /* roi */ )
{
    return apply_scale( dst, src );
}

bool ImageConverter::apply_scale(
    OIIO::ImageBuf &dst, const OIIO::ImageBuf &src )
{
    if ( settings.verbosity > 0 )
        std::cerr << "Applying scale" << std::endl;

    if ( src.spec().find_attribute( attributes::AppliedScale ) )
    {
        status             = Status::ScaleApplicationError;
        last_error_message = "Scale has already been applied.";
        return false;
    }

    UsageTimerWrapper usage_timer(
        src.name(), "applying scale", settings.use_timing );

    float scale  = settings.headroom * settings.scale;
    bool  result = OIIO::ImageBufAlgo::mul( dst, src, scale );
    if ( !result )
    {
        status             = Status::ScaleApplicationError;
        last_error_message = "Failed to apply scale transformation";
    }
    else
    {
        dst.specmod()[attributes::AppliedScale] = scale;
        status                                  = Status::Success;
    }
    return result;
}

bool ImageConverter::apply_crop(
    OIIO::ImageBuf &dst, const OIIO::ImageBuf &src, OIIO::ROI /* roi */ )
{
    return apply_crop( dst, src );
}

bool ImageConverter::apply_crop(
    OIIO::ImageBuf &dst, const OIIO::ImageBuf &src )
{
    if ( settings.verbosity > 0 )
        std::cerr << "Applying crop" << std::endl;

    UsageTimerWrapper usage_timer(
        src.name(), "applying crop", settings.use_timing );

    // Soft crop is no-op. We can apply another crop mode on top of soft.
    // The other modes are destructive.
    if ( settings.crop_mode != Settings::CropMode::Soft )
    {
        std::string applied_crop =
            src.spec().get_string_attribute( attributes::AppliedCrop );
        if ( applied_crop == "Off" || applied_crop == "Hard" )
        {
            status             = Status::CropApplicationError;
            last_error_message = "Crop has already been applied.";
            return false;
        }
    }

    if ( settings.crop_mode == Settings::CropMode::Off )
    {
        if ( !OIIO::ImageBufAlgo::copy( dst, src ) )
        {
            status = Status::CropApplicationError;
            last_error_message =
                "Failed to copy image buffer for crop operation";
            return false;
        }
        dst.specmod().full_x                   = dst.specmod().x;
        dst.specmod().full_y                   = dst.specmod().y;
        dst.specmod().full_width               = dst.specmod().width;
        dst.specmod().full_height              = dst.specmod().height;
        dst.specmod()[attributes::AppliedCrop] = "Off";
    }
    else if ( settings.crop_mode == Settings::CropMode::Hard )
    {
        // OIIO can not currently crop in place.
        if ( &dst == &src )
        {
            OIIO::ImageBuf temp;
            if ( !OIIO::ImageBufAlgo::copy( temp, src ) )
            {
                status = Status::CropApplicationError;
                last_error_message =
                    "Failed to copy image buffer for crop operation";
                return false;
            }

            if ( !OIIO::ImageBufAlgo::crop( dst, temp, temp.roi_full() ) )
            {
                status             = Status::CropApplicationError;
                last_error_message = "Failed to apply crop transformation";
                return false;
            }
        }
        else
        {
            if ( !OIIO::ImageBufAlgo::crop( dst, src, src.roi_full() ) )
            {
                status             = Status::CropApplicationError;
                last_error_message = "Failed to apply crop transformation";
                return false;
            }
        }
        dst.specmod().x                        = 0;
        dst.specmod().y                        = 0;
        dst.specmod().full_x                   = 0;
        dst.specmod().full_y                   = 0;
        dst.specmod()[attributes::AppliedCrop] = "Hard";
    }

    status = Status::Success;
    return true;
}

bool ImageConverter::make_output_path(
    std::string &path, const std::string &suffix )
{
    // Validate input path
    if ( path.empty() )
    {
        status             = Status::EmptyInputFilename;
        last_error_message = "Empty input path provided.";
        return false;
    }
    try
    {
        std::filesystem::path temp_path( path );

        temp_path.replace_extension();
        temp_path += suffix + ".exr";

        std::error_code dir_ec;
        if ( !settings.output_dir.empty() )
        {
            auto new_directory = std::filesystem::path( settings.output_dir );

            auto filename      = temp_path.filename();
            auto old_directory = temp_path.remove_filename();

            new_directory = old_directory / new_directory;

            if ( !std::filesystem::exists( new_directory, dir_ec ) )
            {
                if ( settings.create_dirs )
                {
                    if ( !std::filesystem::create_directory(
                             new_directory, dir_ec ) )
                    {
                        status             = Status::OutputDirectoryError;
                        last_error_message = "Failed to create directory: '" +
                                             new_directory.string() + "'.";
                        return false;
                    }
                }
                else
                {
                    status             = Status::OutputDirectoryError;
                    last_error_message = "Output directory does not exist: '" +
                                         new_directory.string() + "'.";
                    return false;
                }
            }
            temp_path = std::filesystem::absolute( new_directory / filename );
        }

        if ( !settings.overwrite &&
             std::filesystem::exists( temp_path, dir_ec ) )
        {
            status = Status::FileExists;
            last_error_message =
                "Output file already exists: '" + temp_path.string() + "'.";
            return false;
        }

        path   = temp_path.string();
        status = Status::Success;
        return true;
    }
    catch ( const std::exception &e )
    {
        status = Status::InvalidPath;
        last_error_message =
            std::string( "Invalid path format '" ) + path + "': " + e.what();
        return false;
    }
}

void remove_diagnostic_attributes( OIIO::ImageSpec &image_spec )
{
    const std::string keys_to_remove[] = {
        attributes::FoundIlluminant,
        attributes::AppliedWhiteBalance,
        attributes::AppliedLensVignetteCorrection,
        attributes::AppliedLensDistortionCorrection,
        attributes::AppliedLensChromaticAberrationCorrection,
        attributes::AppliedColourTransformMatrix,
        attributes::AppliedCrop,
        attributes::AppliedScale
    };

    for ( size_t i = 0;
          i < sizeof( keys_to_remove ) / sizeof( keys_to_remove[0] );
          i++ )
        image_spec.erase_attribute( keys_to_remove[i] );
}

bool ImageConverter::save_image(
    const std::string    &output_filename,
    const OIIO::ImageBuf &buf,
    OIIO::TypeDesc        data_type )
{
    if ( settings.verbosity > 0 )
        std::cerr << "Saving image: '" << output_filename << "'." << std::endl;

    UsageTimerWrapper usage_timer(
        output_filename, "writing image", settings.use_timing );

    // ST2065-4 demands these conditions met by an OpenEXR file:
    // - ACES AP0 chromaticities,
    // - acesImageContainerFlag present,
    // - no compression.

    const float chromaticities[] = { 0.7347f, 0.2653f, 0.0f,     1.0f,
                                     0.0001f, -0.077f, 0.32168f, 0.33767f };

    OIIO::ImageSpec image_spec = buf.spec();
    image_spec.set_format( data_type );
    image_spec.attribute(
        "chromaticities",
        OIIO::TypeDesc( OIIO::TypeDesc::FLOAT, 8 ),
        chromaticities );
    image_spec["oiio:ColorSpace"] = "lin_ap0_scene";

    if ( !settings.keep_diagnostic_attributes )
    {
        remove_diagnostic_attributes( image_spec );
    }

    bool is_compliant = true;

    if ( data_type != OIIO::TypeDesc::HALF )
    {
        is_compliant = false;

        std::cerr << "Warning: The ST2065-4 standard requires the pixel values "
                  << "to be 16-bit floating point. The output file is not "
                  << "AcesContainer-compliant." << std::endl;
    }

    const auto &compression = settings.compression;
    if ( compression.empty() || compression == "none" )
    {
        image_spec["compression"] = "none";
    }
    else
    {
        image_spec["compression"] = compression;
        is_compliant              = false;

        std::cerr << "Warning: The ST2065-4 standard does not allow compressed "
                  << "files. The output file is not AcesContainer-compliant."
                  << std::endl;
    }

    image_spec["acesImageContainerFlag"] = is_compliant ? 1 : 0;

    auto image_output = OIIO::ImageOutput::create( "exr" );
    bool result       = image_output->open( output_filename, image_spec );
    if ( result )
    {
        result = buf.write( image_output.get() );
    }
    else
    {
        status             = Status::WriteError;
        last_error_message = std::string( "Failed to write file: '" ) +
                             output_filename + "': " + image_output->geterror();
        return false;
    }

    if ( !result )
    {
        status = Status::WriteError;
        last_error_message =
            "Failed to write image data to file: '" + output_filename + "'.";
        return false;
    }

    status = Status::Success;
    return true;
}

bool check_input(
    const std::string      &input_filename,
    ImageConverter::Status &status,
    std::string            &error_message )
{
    // Early validation: check if input file exists and is valid
    if ( input_filename.empty() )
    {
        status        = ImageConverter::Status::EmptyInputFilename;
        error_message = "Empty input filename provided.";
        return false;
    }

    // Validate input file exists using non-throwing error_code overload
    std::error_code ec;
    if ( !std::filesystem::exists( input_filename, ec ) )
    {
        if ( ec )
        {
            status = ImageConverter::Status::FilesystemError;
            error_message =
                std::string( "Filesystem error while checking input file '" ) +
                input_filename + "': " + ec.message();
        }
        else
        {
            status = ImageConverter::Status::InputFileNotFound;
            error_message =
                "Input file does not exist: '" + input_filename + "'.";
        }
        return false;
    }

    return true;
}

bool ImageConverter::process_image( const std::string &input_filename )
{
    if ( !check_input( input_filename, status, last_error_message ) )
    {
        return false;
    }

    std::string output_filename = input_filename;

    if ( !make_output_path( output_filename ) )
    {
        return false;
    }

    OIIO::ParamValueList hints;
    if ( !configure( input_filename, hints ) )
    {
        return false;
    }

    OIIO::ImageBuf buffer;
    if ( !load_image( input_filename, hints, buffer ) )
    {
        return false;
    }

    if ( !process_buffer( buffer, buffer ) )
    {
        return false;
    }

    if ( !save_image( output_filename, buffer ) )
    {
        return false;
    }

    status = Status::Success;
    return true;
}

bool is_empty_or_identity( const std::vector<std::vector<double>> &matrix )
{
    for ( size_t row = 0; row < matrix.size(); row++ )
    {
        const auto &row_vec = matrix[row];

        for ( size_t col = 0; col < row_vec.size(); col++ )
        {
            double expected = row == col ? 1.0 : 0.0;
            if ( row_vec[col] != expected )
                return false;
        }
    }
    return true;
}

bool ImageConverter::process_buffer(
    OIIO::ImageBuf &dst, const OIIO::ImageBuf &src )
{
    const std::string     input_filename = src.name();
    const OIIO::ImageBuf *src_ptr        = &src;

    if ( !apply_lens_correction( dst, *src_ptr ) )
    {
        std::string message = "Failed to apply lens correction to the file: " +
                              input_filename + ". " + last_error_message;
        if ( settings.require_lens_correction )
        {
            last_error_message = message;
            return false;
        }
        else
        {
            std::cerr << "Warning: " << message << std::endl;
        }
    }
    else
    {
        src_ptr = &dst;
    }

    if ( !is_empty_or_identity( _transform_matrix ) )
    {
        if ( !apply_matrix( dst, *src_ptr ) )
        {
            return false;
        }
        src_ptr = &dst;
    }

    if ( settings.scale * settings.headroom != 1.0f )
    {
        if ( !apply_scale( dst, *src_ptr ) )
        {
            return false;
        }
        src_ptr = &dst;
    }

    if ( settings.crop_mode != Settings::CropMode::Soft )
    {
        if ( !apply_crop( dst, *src_ptr ) )
        {
            return false;
        }
        src_ptr = &dst;
    }

    // If every step has happened to be no-op:
    // - lens correction failed, but was optional,
    // - identity matrix,
    // - unity scale,
    // - soft crop;
    // and the destination buffer != source,
    // we need to copy the source buffer.
    if ( src_ptr != &dst )
        dst.copy( src );

    status = Status::Success;
    return true;
}

const std::vector<double> &ImageConverter::get_WB_multipliers() const
{
    return _wb_multipliers;
}

const std::vector<std::vector<double>> &ImageConverter::get_IDT_matrix() const
{
    return _idt_matrix;
}

const std::vector<std::vector<double>> &ImageConverter::get_CAT_matrix() const
{
    return _cat_matrix;
}

const std::vector<std::vector<double>> &
ImageConverter::get_transform_matrix() const
{
    return _transform_matrix;
}
} //namespace util
} //namespace rta
