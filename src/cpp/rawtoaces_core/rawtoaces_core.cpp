// SPDX-License-Identifier: Apache-2.0
// Copyright Contributors to the rawtoaces Project.

#include <rawtoaces/rawtoaces_core.h>

#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <cmath>

#include "rawtoaces_core_priv.h"
#include "core_math.h"
#include "define.h"

namespace rta
{
namespace core
{

TransformSolver::TransformSolver()
    : transform_matrix( 3, std::vector<double>( 3, 0 ) ), verbosity( 0 )
{
    transform_matrix[0][0] = 1.0;
    transform_matrix[1][1] = 1.0;
    transform_matrix[2][2] = 1.0;
}

/// Calculate the chromaticity values (x, y) based on correlated color temperature (CCT).
/// The function converts a correlated color temperature to CIE 1931 chromaticity coordinates
/// using empirical formulas for different temperature ranges.
///
/// @param cct The correlated color temperature in Kelvin
/// @return A vector containing [x, y] chromaticity coordinates
std::vector<double> CCT_to_xy( const double &cct )
{
    double x;
    if ( cct >= 4002.15 && cct <= 7003.77 )
    {
        x =
            ( 0.244063 + 99.11 / cct +
              2.9678 * 1000000 / ( std::pow( cct, 2 ) ) -
              4.6070 * 1000000000 / ( std::pow( cct, 3 ) ) );
    }
    else
    {
        x =
            ( 0.237040 + 247.48 / cct +
              1.9018 * 1000000 / ( std::pow( cct, 2 ) ) -
              2.0064 * 1000000000 / ( std::pow( cct, 3 ) ) );
    }

    double y = -3.0 * ( std::pow( x, 2 ) ) + 2.87 * x - 0.275;

    return { x, y };
}

void calculate_daylight_SPD( const int &cct_input, Spectrum &spectrum )
{
    constexpr size_t count = sizeof( s_series ) / sizeof( s_series[0] );
    assert( count == 54 );
    assert(
        ( s_series[1].wl - s_series[0].wl ) * (int)( count - 1 ) ==
        ( s_series[53].wl - s_series[0].wl ) );

    double cct;
    if ( cct_input >= 40 && cct_input <= 250 )
        cct = cct_input * 100 * 1.4387752 / 1.438;
    else if ( cct_input >= 4000 && cct_input <= 25000 )
        cct = cct_input * 1.0;
    else
        assert( false );

    std::vector<double> xy = CCT_to_xy( cct );

    double m0 = 0.0241 + 0.2562 * xy[0] - 0.7341 * xy[1];
    double m1 = ( -1.3515 - 1.7703 * xy[0] + 5.9114 * xy[1] ) / m0;
    double m2 = ( 0.03000 - 31.4424 * xy[0] + 30.0717 * xy[1] ) / m0;

    rta::core::Spectrum::Shape src_shape = { (float)s_series[0].wl,
                                             (float)s_series[53].wl,
                                             (float)s_series[1].wl -
                                                 s_series[0].wl };

    rta::core::Spectrum s0( 0, src_shape );
    rta::core::Spectrum s1( 0, src_shape );
    rta::core::Spectrum s2( 0, src_shape );

    for ( size_t i = 0; i < count; i++ )
    {
        s0.values[i] = s_series[i].RGB[0];
        s1.values[i] = s_series[i].RGB[1] * m1;
        s2.values[i] = s_series[i].RGB[2] * m2;
    }

    spectrum = s0 + s1 + s2;
    spectrum.reshape();
}

void calculate_blackbody_SPD( const int &kelvin, Spectrum &spectrum )
{
    assert( kelvin >= 1500 && kelvin < 4000 );

    spectrum.values.clear();

    for ( int wavelength = 380; wavelength <= 780; wavelength += 5 )
    {
        double lambda = wavelength / 1e9;
        double c1     = 2 * plancks_constant * ( std::pow( light_speed, 2 ) );
        double c2     = ( plancks_constant * light_speed ) /
                    ( boltzmann_constant * lambda * kelvin );
        spectrum.values.push_back(
            c1 * k_pi / ( std::pow( lambda, 5 ) * ( std::exp( c2 ) - 1 ) ) );
    }
}

/// Generate illuminant spectral data based on type and temperature.
/// Creates spectral power distribution data for either daylight or blackbody illuminants
/// depending on the specified type and correlated color temperature. The function
/// automatically selects the appropriate calculation method (daylight vs blackbody).
///
/// @param cct Correlated colour temperature: full Kelvin (daylight 4000-25000 or blackbody 1500-3999) or short daylight form (40-250, see `calculate_daylight_SPD`).
/// @param type Type of light source (e.g. "d50", "d65", "d75", "A", "B", "C", "D50", "D65", "D75")
/// @param is_daylight True if the light source is a daylight source, false if it is a blackbody source
/// @param illuminant Reference to SpectralData object to fill with generated illuminant data
/// @param error_message a destination for any potential error message.
/// @return `true` if generated successfully.
/// @pre cct is in valid range for the specified illuminant type
bool generate_illuminant(
    int                cct,
    const std::string &type,
    bool               is_daylight,
    SpectralData      &illuminant,
    std::string       &error_message )
{
    illuminant.data.clear();

    auto main_iter =
        illuminant.data.emplace( "main", SpectralData::SpectralSet() ).first;
    auto &main_spectral_set = main_iter->second;

    // Add the power channel and get a reference to it
    auto &power_data = main_spectral_set.emplace_back(
        SpectralData::SpectralChannel( "power", Spectrum( 0 ) ) );
    auto &power_spectrum = power_data.second;

    illuminant.type = type;
    if ( is_daylight )
    {
        if ( cct < 40 || ( cct > 250 && cct < 4000 ) || cct > 25000 )
        {
            error_message =
                "The range of Correlated Color Temperature for "
                "Day Light should be from 4000 to 25000.\n";
            return false;
        }

        calculate_daylight_SPD( cct, power_spectrum );
    }
    else
    {
        if ( cct < 1500 || cct >= 4000 )
        {
            error_message =
                "The range of Color Temperature for BlackBody "
                "should be from 1500 to 3999.\n";
            return false;
        }

        calculate_blackbody_SPD( cct, power_spectrum );
    }

    return true;
}

SpectralSolver::SpectralSolver(
    const std::vector<std::string> &search_directories )
    : _search_directories( search_directories ), _wb_multipliers( 3, 1.0 )
{}

/// Scale the illuminant (Light Source) to camera sensitivity data using the green channel.
/// This function normalizes the illuminant spectral data by scaling it based on the camera's
/// green channel. The scaling ensures proper integration between camera sensitivity
/// and illuminant data for accurate color calculations.
///
/// @param camera Camera sensitivity data containing RGB channel information
/// @param illuminant Light source data to be scaled (modified in-place)
/// @pre camera contains valid RGB channel data and illuminant contains power spectrum data
void scale_illuminant( const SpectralData &camera, SpectralData &illuminant )
{
    const Spectrum &camera_spectrum     = camera["G"];
    Spectrum       &illuminant_spectrum = illuminant["power"];

    double scale = 1.0 / ( camera_spectrum * illuminant_spectrum ).integrate();
    illuminant_spectrum *= scale;
}

/// Check if two strings are not equal, ignoring case differences.
/// @param str1 First string to compare
/// @param str2 Second string to compare
/// @return true if strings are different (case-insensitive), false if they match
bool is_not_equal_insensitive(
    const std::string &str1, const std::string &str2 )
{
    return cmp_str( str1.c_str(), str2.c_str() ) != 0;
}

std::vector<std::string>
SpectralSolver::collect_data_files( const std::string &type ) const
{
    std::vector<std::string> result;

    for ( const auto &directory: _search_directories )
    {
        if ( std::filesystem::is_directory( directory ) )
        {
            std::filesystem::path type_path( directory );
            type_path.append( type );
            if ( std::filesystem::exists( type_path ) )
            {
                auto it = std::filesystem::directory_iterator( type_path );
                for ( auto filename: it )
                {
                    auto path = filename.path();
                    if ( path.extension() == ".json" )
                    {
                        result.push_back( path.string() );
                    }
                }
            }
            else
            {
                std::cerr << "Warning: Directory '" << type_path.string()
                          << "' does not exist." << std::endl;
            }
        }
        else
        {
            if ( std::filesystem::exists( directory ) )
            {
                std::cerr << "Warning: Database location '" << directory
                          << "' is not a directory." << std::endl;
            }
            else
            {
                std::cerr << "Warning: Database location '" << directory
                          << "' does not exist." << std::endl;
            }
        }
    }
    return result;
}

/// Add the aliases from the "data" section of an alias file. The aliases which
/// are already known take precedence.
/// @throws nlohmann::json::exception if the section is malformed.
static void collect_aliases_from_json(
    const nlohmann::json               &mapping_data,
    const std::string                  &type,
    std::map<std::string, std::string> &make_aliases,
    std::map<
        std::string,
        std::map<std::string, std::pair<std::string, std::string>>>
        &model_aliases )
{
    if ( !mapping_data.contains( type ) )
        return;

    const auto &type_mapping = mapping_data.at( type );

    if ( type_mapping.contains( "make" ) )
    {
        for ( const auto &[src_make, dst_make]:
              type_mapping.at( "make" ).items() )
        {
            make_aliases.emplace( src_make, dst_make.get<std::string>() );
        }
    }

    if ( type_mapping.contains( "model" ) )
    {
        for ( const auto &[src_make, models]:
              type_mapping.at( "model" ).items() )
        {
            for ( const auto &[src_model, dst]: models.items() )
            {
                auto dst_make  = dst.at( "make" ).get<std::string>();
                auto dst_model = dst.at( "model" ).get<std::string>();
                model_aliases[src_make].emplace(
                    src_model, std::make_pair( dst_make, dst_model ) );
            }
        }
    }
}

bool SpectralSolver::collect_aliases(
    const std::string                  &type,
    std::map<std::string, std::string> &make_aliases,
    std::map<
        std::string,
        std::map<std::string, std::pair<std::string, std::string>>>
        &model_aliases ) const
{
    for ( const auto &directory: _search_directories )
    {
        std::filesystem::path path( directory );
        path.append( "aliases.json" );

        if ( std::filesystem::exists( path ) )
        {
            // For now we consider the aliases files optional.
            // In a case of error, we just skip the file and process the next
            // one. We still want to report warnings to let the user a chance
            // to fix broken files.

            std::ifstream ifstream( path );
            if ( !ifstream.is_open() )
            {
                std::cerr << "Warning: cannot open file " << path.string()
                          << "." << std::endl;
                continue;
            }

            // A value of a wrong type or a missing key also throws, so the
            // whole file is processed here, not only the parsing.
            try
            {
                const auto file_data = nlohmann::json::parse( ifstream );
                if ( !file_data.contains( "data" ) )
                {
                    std::cerr << "Warning: the alias file " << path.string()
                              << " must contain the 'data' section."
                              << std::endl;
                    continue;
                }

                collect_aliases_from_json(
                    file_data.at( "data" ), type, make_aliases, model_aliases );
            }
            catch ( const std::exception &error )
            {
                std::cerr << "Warning: JSON parsing of the alias file "
                          << path.string()
                          << " failed with error: " << error.what() << "."
                          << std::endl;
                continue;
            }
        }
    }

    return true;
}

bool SpectralSolver::load_spectral_data(
    const std::string &file_path, SpectralData &out_data )
{
    std::filesystem::path path( file_path );

    if ( path.is_absolute() )
    {
        return out_data.load( file_path );
    }
    else
    {
        for ( const auto &directory: _search_directories )
        {
            std::filesystem::path search_path( directory );
            search_path.append( file_path );

            if ( std::filesystem::exists( search_path ) )
            {
                return out_data.load( search_path.string() );
            }
        }

        return false;
    }
}

bool SpectralSolver::find_camera(
    const std::string &make, const std::string &model )
{
    assert( !make.empty() );
    assert( !model.empty() );

    if ( !is_not_equal_insensitive( camera.manufacturer, make ) &&
         !is_not_equal_insensitive( camera.model, model ) )
    {
        return true;
    }

    std::string dst_make  = make;
    std::string dst_model = model;

    std::map<std::string, std::string> make_aliases;
    std::map<
        std::string,
        std::map<std::string, std::pair<std::string, std::string>>>
        model_aliases;

    if ( collect_aliases( "camera", make_aliases, model_aliases ) )
    {

        bool found_make_alias = false;
        for ( const auto &[alias_src_make, alias_dst_make]: make_aliases )
        {
            if ( is_not_equal_insensitive( make, alias_src_make ) )
                continue;

            dst_make         = alias_dst_make;
            found_make_alias = true;
            break;
        }

        bool found_model_alias = false;
        for ( const auto &[alias_src_make, alias_src_dict]: model_aliases )
        {
            if ( is_not_equal_insensitive( dst_make, alias_src_make ) )
                continue;

            for ( const auto &[alias_src_model, alias_dst_pair]:
                  alias_src_dict )
            {
                if ( is_not_equal_insensitive( model, alias_src_model ) )
                    continue;
                dst_make          = alias_dst_pair.first;
                dst_model         = alias_dst_pair.second;
                found_model_alias = true;
                break;
            }

            if ( found_model_alias )
                break;
        }

        if ( found_make_alias || found_model_alias )
        {
            if ( !is_not_equal_insensitive( camera.manufacturer, dst_make ) &&
                 !is_not_equal_insensitive( camera.model, dst_model ) )
            {
                return true;
            }
        }
    }

    auto camera_files = collect_data_files( "camera" );

    for ( const auto &camera_file: camera_files )
    {
        camera.load( camera_file );

        if ( is_not_equal_insensitive( camera.manufacturer, dst_make ) )
            continue;
        if ( is_not_equal_insensitive( camera.model, dst_model ) )
            continue;
        return true;
    }
    return false;
}

bool SpectralSolver::find_illuminant( const std::string &type )
{
    assert( !type.empty() );

    if ( !is_not_equal_insensitive( illuminant.type, type ) )
    {
        return true;
    }

    bool starts_with_d = std::tolower( type.front() ) == 'd';
    bool ends_with_k   = std::tolower( type.back() ) == 'k';

    // daylight ("D" + Numeric values)
    bool is_daylight = starts_with_d && !ends_with_k;
    // blackbody (Numeric values + "K")
    bool is_blackbody = !starts_with_d && ends_with_k;

    if ( is_daylight )
    {
        int               cct             = atoi( type.substr( 1 ).c_str() );
        const std::string illuminant_type = "d" + std::to_string( cct );
        return generate_illuminant(
            cct, illuminant_type, true, illuminant, last_error_message );
    }
    else if ( is_blackbody )
    {
        int cct = atoi( type.substr( 0, type.length() - 1 ).c_str() );
        const std::string illuminant_type = std::to_string( cct ) + "k";
        return generate_illuminant(
            cct, illuminant_type, false, illuminant, last_error_message );
    }
    else
    {
        auto illuminant_files = collect_data_files( "illuminant" );

        for ( const auto &illuminant_file: illuminant_files )
        {
            if ( !illuminant.load( illuminant_file ) )
                continue;
            if ( is_not_equal_insensitive( illuminant.type, type ) )
                continue;
            return true;
        }
    }

    return false;
}

/// Check that a curve is sampled the way the solver expects.
/// The data can come from a file or be assigned by the caller, so it has to be
/// checked before the curves are combined.
static bool check_sampling(
    const SpectralData::SpectralChannel &channel,
    const std::string                   &data_name,
    std::string                         &error_message )
{
    const auto &[name, spectrum] = channel;
    const size_t expected_count  = Spectrum().values.size();

    if ( !( spectrum.shape == Spectrum::ReferenceShape ) ||
         spectrum.values.size() != expected_count )
    {
        error_message = data_name + " data is invalid. The channel '" + name +
                        "' does not match the reference sampling.";
        return false;
    }
    return true;
}

/// Check that the "main" set has all of the given channels, and that all
/// channels are sampled the way the solver expects.
/// @pre the "main" set exists.
static bool check_channels(
    const SpectralData             &data,
    const std::vector<std::string> &channel_names,
    const std::string              &data_name,
    std::string                    &error_message )
{
    const auto &main_set = data.data.at( "main" );

    for ( const auto &name: channel_names )
    {
        auto has_name = [&]( const SpectralData::SpectralChannel &channel ) {
            return channel.first == name;
        };
        if ( std::none_of( main_set.begin(), main_set.end(), has_name ) )
        {
            error_message = data_name + " data is invalid. The channel '" +
                            name + "' is missing.";
            return false;
        }
    }

    for ( const auto &channel: main_set )
    {
        if ( !check_sampling( channel, data_name, error_message ) )
            return false;
    }
    return true;
}

/// Check that the illuminant has a single, correctly sampled power curve.
static bool
check_illuminant( const SpectralData &data, std::string &error_message )
{
    const auto main_set = data.data.find( "main" );
    if ( main_set == data.data.end() || main_set->second.size() != 1 )
    {
        error_message =
            "Illuminant data is invalid. The data set 'main' must "
            "have one channel.";
        return false;
    }
    return check_channels( data, { "power" }, "Illuminant", error_message );
}

bool SpectralSolver::find_illuminant( const std::vector<double> &wb )
{
    if ( camera.data.count( "main" ) == 0 ||
         camera.data.at( "main" ).size() != 3 )
    {
        last_error_message =
            "Camera needs to be initialised prior to calling "
            "SpectralSolver::find_illuminant().";
        return false;
    }

    if ( wb.size() != 3 )
    {
        last_error_message =
            "SpectralSolver::find_illuminant() needs three "
            "white balance multipliers.";
        return false;
    }

    if ( !check_channels(
             camera, { "R", "G", "B" }, "Camera", last_error_message ) )
        return false;

    if ( _all_illuminants.empty() )
    {
        // Daylight - pre-calculate
        for ( int cct = 4000; cct <= 25000; cct += 500 )
        {
            SpectralData     &illuminant_data = _all_illuminants.emplace_back();
            const std::string type = "d" + std::to_string( cct / 100 );

            [[maybe_unused]] bool success = generate_illuminant(
                cct, type, true, illuminant_data, last_error_message );
            assert( success );
        }

        // Blackbody - pre-calculate
        for ( int cct = 1500; cct < 4000; cct += 500 )
        {
            SpectralData     &illuminant_data = _all_illuminants.emplace_back();
            const std::string type            = std::to_string( cct ) + "k";

            [[maybe_unused]] bool success = generate_illuminant(
                cct, type, false, illuminant_data, last_error_message );
            assert( success );
        }

        auto illuminant_files = collect_data_files( "illuminant" );

        for ( const auto &illuminant_file: illuminant_files )
        {
            SpectralData &illuminant_data = _all_illuminants.emplace_back();
            std::string   error_message;
            if ( !illuminant_data.load(
                     illuminant_file, true, &error_message ) ||
                 !check_illuminant( illuminant_data, error_message ) )
            {
                if ( verbosity > 0 )
                    std::cerr << "Warning: Skipping the illuminant file '"
                              << illuminant_file << "'. " << error_message
                              << std::endl;
                _all_illuminants.pop_back();
                continue;
            }
        }
    }

    // SSE: Sum of Squared Errors
    double sse = max_double_value;

    for ( auto &current_illuminant: _all_illuminants )
    {
        std::vector<double> wb_tmp =
            _calculate_WB( camera, current_illuminant );
        double sse_tmp = math::calculate_SSE( wb_tmp, wb );

        if ( sse_tmp < sse )
        {
            sse             = sse_tmp;
            illuminant      = current_illuminant;
            _wb_multipliers = wb_tmp;
        }
    }

    if ( verbosity > 1 )
        std::cerr << "The illuminant calculated to be the best match to the "
                  << "camera metadata is '" << illuminant.type << "'."
                  << std::endl;

    return true;
}

bool SpectralSolver::calculate_WB()
{
    if ( camera.data.count( "main" ) == 0 ||
         camera.data.at( "main" ).size() != 3 )
    {
        last_error_message =
            "Camera needs to be initialised prior to calling "
            "SpectralSolver::calculate_WB().";
        return false;
    }

    if ( illuminant.data.count( "main" ) == 0 ||
         illuminant.data.at( "main" ).size() != 1 )
    {
        last_error_message =
            "Illuminant needs to be initialised prior to "
            "calling SpectralSolver::calculate_WB().";
        return false;
    }

    if ( !check_channels(
             camera, { "R", "G", "B" }, "Camera", last_error_message ) ||
         !check_illuminant( illuminant, last_error_message ) )
        return false;

    _wb_multipliers = _calculate_WB( camera, illuminant );
    return true;
}

/// Calculate the middle product based on training data and illuminant data.
/// This function computes spectral transformations using the training data
/// and illuminant information. The result is a 2D vector representing spectral
/// transformations across the training patches under the specified illuminant.
///
/// @param illuminant Illuminant data containing power spectrum information
/// @param training_data Training data for spectral calculations
/// @return Vector of spectra, each containing wavelength samples
std::vector<Spectrum> calculate_TI(
    const SpectralData &illuminant, const SpectralData &training_data )
{
    std::vector<Spectrum> result;

    const Spectrum &illuminant_spectrum = illuminant["power"];
    for ( auto &[name, training_spectrum]: training_data.data.at( "main" ) )
    {
        result.push_back( training_spectrum * illuminant_spectrum );
    }

    return result;
}

/// Calculate white balance multipliers based on camera sensitivity and illuminant data.
/// This function computes RGB white balance multipliers by integrating camera spectral
/// sensitivity with illuminant power spectrum. The multipliers normalize the camera
/// response to achieve proper white balance under the specified illuminant conditions.
/// The function scales the illuminant to camera sensitivity data and normalizes to the green channel.
///
/// @param camera Camera sensitivity data containing RGB spectral information
/// @param illuminant Illuminant data (modified in-place by scale_illuminant)

/// @return Vector of 3 white balance multipliers [R, G, B] normalized to green channel
std::vector<double>
_calculate_WB( const SpectralData &camera, SpectralData &illuminant )
{
    scale_illuminant( camera, illuminant );

    const Spectrum &camera_r            = camera["R"];
    const Spectrum &camera_b            = camera["B"];
    const Spectrum &illuminant_spectrum = illuminant["power"];

    double r = ( camera_r * illuminant_spectrum ).integrate();
    double b = ( camera_b * illuminant_spectrum ).integrate();

    // Normalise to the green channel.
    std::vector<double> wb = { 1.0 / r, 1.0, 1.0 / b };
    return wb;
}

/// Calculate CIE XYZ tristimulus values from training illuminant data.
/// This function computes XYZ tristimulus values for each training patch based on
/// the training illuminant data (TI) and applies color adaptation transformation.
/// The result represents how the training patches appear in CIE XYZ color space
/// under the specified illuminant conditions.
///
/// @param observer CIE 1931 color matching functions (X, Y, Z)
/// @param illuminant Illuminant data containing power spectrum information
/// @param training_illuminants Training patches transformed by illuminant (from calculate_TI)
/// @return 2D vector containing XYZ values for each training patch
std::vector<std::vector<double>> calculate_XYZ(
    const SpectralData          &observer,
    const SpectralData          &illuminant,
    const std::vector<Spectrum> &training_illuminants )
{
    assert( training_illuminants.size() > 0 );
    assert( training_illuminants[0].values.size() == 81 );

    std::vector<double> reference_white_point(
        ACES_white_point_XYZ, ACES_white_point_XYZ + 3 );
    std::vector<std::vector<double>> XYZ;

    const Spectrum &observer_x          = observer["X"];
    const Spectrum &observer_y          = observer["Y"];
    const Spectrum &observer_z          = observer["Z"];
    const Spectrum &illuminant_spectrum = illuminant["power"];

    double scale = 1.0 / ( observer_y * illuminant_spectrum ).integrate();

    for ( auto &training_illuminant: training_illuminants )
    {
        auto &xyz = XYZ.emplace_back( 3 );
        xyz[0]    = ( training_illuminant * observer_x ).integrate() * scale;
        xyz[1]    = ( training_illuminant * observer_y ).integrate() * scale;
        xyz[2]    = ( training_illuminant * observer_z ).integrate() * scale;
    }

    std::vector<double> source_white_point( 3 );
    double              y = ( observer_y * illuminant_spectrum ).integrate();
    source_white_point[0] =
        ( observer_x * illuminant_spectrum ).integrate() / y;
    source_white_point[1] = 1.0;
    source_white_point[2] =
        ( observer_z * illuminant_spectrum ).integrate() / y;

    auto CAT_matrix =
        math::calculate_CAT( source_white_point, reference_white_point, false );

    XYZ = math::product( XYZ, math::transposed( CAT_matrix ) );

    return XYZ;
}

/// Calculate white-balanced linearized camera RGB responses from training illuminant data.
/// This function computes RGB camera responses for each training patch under the specified
/// illuminant, applying white balance multipliers to normalize the responses. The result
/// represents how the camera would record each training patch in RGB color space.
///
/// @param camera Camera sensitivity data containing RGB spectral information
/// @param illuminant Illuminant data containing power spectrum information
/// @param WB_multipliers White balance multipliers from calculate_WB function
/// @param training_illuminants Training patches transformed by illuminant (from calculate_TI)
/// @return 2D vector containing RGB values for each training patch
std::vector<std::vector<double>> calculate_RGB(
    const SpectralData          &camera,
    const std::vector<double>   &WB_multipliers,
    const std::vector<Spectrum> &training_illuminants )
{
    assert( training_illuminants.size() > 0 );
    assert( training_illuminants[0].values.size() == 81 );

    const Spectrum &camera_r = camera["R"];
    const Spectrum &camera_g = camera["G"];
    const Spectrum &camera_b = camera["B"];

    std::vector<std::vector<double>> RGB;
    for ( auto &training_illuminant: training_illuminants )
    {
        auto &rgb = RGB.emplace_back( 3 );
        rgb[0] =
            ( training_illuminant * camera_r ).integrate() * WB_multipliers[0];
        rgb[1] =
            ( training_illuminant * camera_g ).integrate() * WB_multipliers[1];
        rgb[2] =
            ( training_illuminant * camera_b ).integrate() * WB_multipliers[2];
    }

    return RGB;
}

/// Perform curve fitting optimization to find optimal IDT matrix parameters.
/// This function uses the Ceres optimization library to find the best 6-parameter
/// IDT matrix that minimizes the difference between camera RGB responses and
/// target XYZ values across all training patches. The optimization process
/// iteratively adjusts the beta_params parameters to achieve the best color transformation.
///
/// @param source_RGB Camera RGB responses for training patches
/// @param target_XYZ Target XYZ values for training patches
/// @param verbosity Verbosity level for optimization output:
/// - 0-2: No output from solver
/// - 3: Ceres solver full report and computed IDT matrix to stderr
/// - 4: Additionally enables Ceres minimizer progress to stdout
/// @param out_IDT_matrix Output IDT matrix computed from optimized parameters
/// @return true if optimization succeeded, false otherwise
bool curveFit(
    const std::vector<std::vector<double>> &source_RGB,
    const std::vector<std::vector<double>> &target_XYZ,
    int                                     verbosity,
    std::vector<std::vector<double>>       &out_IDT_matrix )
{
    if ( math::solve_spectral_transform(
             source_RGB, target_XYZ, verbosity, out_IDT_matrix ) )
    {
        if ( verbosity > 2 )
        {
            std::cerr << "The IDT matrix is ..." << std::endl;
            for ( int i = 0; i < 3; i++ )
            {
                std::cerr << "   " << out_IDT_matrix[i][0] << " "
                          << out_IDT_matrix[i][1] << " " << out_IDT_matrix[i][2]
                          << std::endl;
            }
        }
        return true;
    }

    return false;
}

bool SpectralSolver::calculate_transform()
{
    if ( camera.data.count( "main" ) == 0 ||
         camera.data.at( "main" ).size() != 3 )
    {
        last_error_message =
            "Camera needs to be initialised prior to calling "
            "SpectralSolver::calculate_transform().";
        return false;
    }

    if ( illuminant.data.count( "main" ) == 0 ||
         illuminant.data.at( "main" ).size() != 1 )
    {
        last_error_message =
            "Illuminant needs to be initialised prior to "
            "calling SpectralSolver::calculate_transform().";
        return false;
    }

    if ( observer.data.count( "main" ) == 0 ||
         observer.data.at( "main" ).size() != 3 )
    {
        last_error_message =
            "Observer needs to be initialised prior to "
            "calling SpectralSolver::calculate_transform().";
        return false;
    }

    if ( training_data.data.count( "main" ) == 0 ||
         training_data.data.at( "main" ).empty() )
    {
        last_error_message =
            "Training data needs to be initialised prior to "
            "calling SpectralSolver::calculate_transform().";
        return false;
    }

    if ( !check_channels(
             camera, { "R", "G", "B" }, "Camera", last_error_message ) ||
         !check_illuminant( illuminant, last_error_message ) ||
         !check_channels(
             observer, { "X", "Y", "Z" }, "Observer", last_error_message ) ||
         !check_channels( training_data, {}, "Training", last_error_message ) )
        return false;

    auto TI  = calculate_TI( illuminant, training_data );
    auto RGB = calculate_RGB( camera, _wb_multipliers, TI );
    auto XYZ = calculate_XYZ( observer, illuminant, TI );

    return curveFit( RGB, XYZ, verbosity, transform_matrix );
}

bool SpectralSolver::calculate_IDT_matrix()
{
    return calculate_transform();
}

//	=====================================================================
//  Get Idt matrix if CalIDT() succeeds
//
//	inputs:
//         N/A
//
//	outputs:
//      const vector< vector < double > >: _idt matrix (3 x 3)

const std::vector<std::vector<double>> &SpectralSolver::get_IDT_matrix() const
{
    return transform_matrix;
}

const std::vector<double> &SpectralSolver::get_WB_multipliers() const
{
    return _wb_multipliers;
}

MetadataSolver::MetadataSolver( const core::Metadata &metadata )
    : _metadata( metadata )
{}

/// This function converts Kelvin to the Mired scale.
/// Mired = 1,000,000 / Kelvin, providing a more perceptually uniform scale for color temperature adjustments.
///
/// @param kelvin Temperature in Kelvin
/// @return Color temperature in Mired units
/// @pre kelvin must be positive and non-zero
double kelvin_to_mired( const double kelvin )
{
    return 1.0E06 / kelvin;
}

/// Convert Mired units to Kelvin.
/// This function converts color temperature from Mired scale back to Kelvin.
///
/// @param mired Color temperature in Mired units
/// @return Color temperature in Kelvin
/// @pre mired must be positive and non-zero
double mired_to_kelvin( const double mired )
{
    return 1.0E06 / mired;
}

/// Calculate the Robertson length for color temperature interpolation.
/// This function computes the distance between two points in CIE 1960 UCS color space
/// using the Robertson method. It's used for interpolating color adaptation matrices
/// between different color temperatures during color space transformations.
///
/// @param source_uv Source point coordinates in CIE 1960 UCS space [u, v]
/// @param target_uvt Target point coordinates in CIE 1960 UCS space with temperature [u, v, t]
/// @return Distance between the two points in UCS color space
/// @pre source_uv.size() >= 2, target_uvt.size() >= 3
double robertson_length(
    const std::vector<double> &source_uv,
    const std::vector<double> &target_uvt )
{
    double t      = target_uvt[2];
    double sign   = t < 0 ? -1.0 : t > 0 ? 1.0 : 0.0;
    double slope0 = -sign / std::sqrt( 1 + t * t );
    double slope1 = t * slope0;

    return slope0 * ( source_uv[1] - target_uvt[1] ) -
           slope1 * ( source_uv[0] - target_uvt[0] );
}

/// Convert EXIF light source tag to correlated color temperature.
/// This function maps EXIF light source tags to their corresponding color temperatures
/// in Kelvin. It handles both standard EXIF values (0-22) and extended values (≥32768).
/// Extended values are converted by subtracting 32768 from the tag value.
///
/// @param tag EXIF light source tag value
/// @return Correlated color temperature in Kelvin
/// @pre tag is a valid EXIF light source identifier
double light_source_to_color_temp( const unsigned short tag )
{

    if ( tag >= 32768 )
        return ( static_cast<double>( tag ) ) - 32768.0;

    uint16_t exif_light_source_temperature_map[][2] = {
        { 0, 5500 },  { 1, 5500 },  { 2, 3500 },  { 3, 3400 },
        { 10, 5550 }, { 17, 2856 }, { 18, 4874 }, { 19, 6774 },
        { 20, 5500 }, { 21, 6500 }, { 22, 7500 }
    };

    for ( int i = 0; i < countSize( exif_light_source_temperature_map ); i++ )
    {
        if ( exif_light_source_temperature_map[i][0] ==
             static_cast<uint16_t>( tag ) )
        {
            return ( static_cast<double>(
                exif_light_source_temperature_map[i][1] ) );
        }
    }

    return 5500.0;
}

/// Estimate the correlated color temperature of XYZ values using the Robertson
/// method, interpolating between the known points in CIE 1960 UCS space.
/// The result is in mired rather than Kelvin, as both the Robertson table and
/// the DNG solver work in mired, which avoids converting to Kelvin and back.
///
/// @param XYZ XYZ color values [X, Y, Z]
/// @return Correlated color temperature in mired, clamped to 20-500
///         (50000K-2000K)
double XYZ_to_mired( const std::vector<double> &XYZ )
{
    std::vector<double> uv                  = math::XYZ_to_uv( XYZ );
    int                 num_robertson_table = countSize( robertson_uvt_table );
    int                 i;

    double mired;
    double distance_this = 0.0, distance_prev = 0.0;

    for ( i = 0; i < num_robertson_table; i++ )
    {
        std::vector<double> robertson(
            robertson_uvt_table[i],
            robertson_uvt_table[i] + countSize( robertson_uvt_table[i] ) );
        distance_this = robertson_length( uv, robertson );
        if ( distance_this <= 0.0 )
        {
            break;
        }
        distance_prev = distance_this;
    }

    if ( i == 0 )
        mired = robertson_mired_table[0];
    else if ( i >= num_robertson_table )
        mired = robertson_mired_table[num_robertson_table - 1];
    else
        mired =
            robertson_mired_table[i - 1] +
            distance_prev *
                ( robertson_mired_table[i] - robertson_mired_table[i - 1] ) /
                ( distance_prev - distance_this );

    // Clamp to the temperature range the DNG solver searches within.
    return std::clamp(
        mired, kelvin_to_mired( 50000.0 ), kelvin_to_mired( 2000.0 ) );
}

/// Calculate weighted interpolation between two camera matrices based on Mired values.
/// This function performs linear interpolation between two camera transformation matrices
/// based on the position of a target Mired value between two reference Mired values.
/// The interpolation weight is calculated as (mired_start - mired_target) / (mired_start - mired_end),
/// ensuring smooth transitions between different color temperature calibration points.
///
/// @param mired_target Target Mired value for interpolation
/// @param mired_start First reference Mired value (start of interpolation range)
/// @param mired_end Second reference Mired value (end of interpolation range)
/// @param matrix_start First camera transformation matrix
/// @param matrix_end Second camera transformation matrix
/// @return Interpolated camera transformation matrix
/// @pre mired_start != mired_end to avoid division by zero
std::vector<std::vector<double>> XYZ_to_camera_weighted_matrix(
    const double              &mired_target,
    const double              &mired_start,
    const double              &mired_end,
    const std::vector<double> &matrix_start,
    const std::vector<double> &matrix_end )
{
    assert( matrix_start.size() == matrix_end.size() );
    assert( matrix_start.size() % 3 == 0 );
    assert( std::fabs( mired_start - mired_end ) > 1e-9 );

    double weight = std::max(
        0.0,
        std::min(
            1.0,
            ( mired_start - mired_target ) / ( mired_start - mired_end ) ) );

    size_t                           rows = matrix_start.size() / 3;
    std::vector<std::vector<double>> result( rows );

    for ( size_t row = 0, index = 0; row < rows; row++ )
    {
        result[row].resize( 3 );
        for ( size_t col = 0; col < 3; col++ )
        {
            double val1      = matrix_start[index] * ( 1.0 - weight );
            double val2      = matrix_end[index] * weight;
            result[row][col] = val1 + val2;
            index++;
        }
    }

    return result;
}

/// Calculate the camera colour space to XYZ transform matrix.
/// This function calls the XYZ_to_camera_weighted_matrix() and
/// calculates the inverse matrix of its result.
///
/// @param mired_target Target Mired value for interpolation
/// @param mired_start First reference Mired value (start of interpolation range)
/// @param mired_end Second reference Mired value (end of interpolation range)
/// @param matrix_start First camera transformation matrix
/// @param matrix_end Second camera transformation matrix
/// @param out_matrix Output parameter to hold the calculated matrix.
/// @return True on success
/// @pre mired_start != mired_end to avoid division by zero.
/// @pre calculated XYZ to camera matrix must be inversible.
bool camera_to_XYZ_weighted_matrix(
    const double                     &mired_target,
    const double                     &mired_start,
    const double                     &mired_end,
    const std::vector<double>        &matrix_start,
    const std::vector<double>        &matrix_end,
    std::vector<std::vector<double>> &out_matrix,
    std::string                      &error_message )
{
    auto XYZ_to_camera_matrix = XYZ_to_camera_weighted_matrix(
        mired_target, mired_start, mired_end, matrix_start, matrix_end );

    if ( !math::inverse( XYZ_to_camera_matrix, out_matrix ) )
    {
        error_message = "Found XYZ-to-camera matrix is not invertible.";
        out_matrix.resize( 0 );
        return false;
    }

    return true;
}

/// Stack the rows of a matrix to convert from one-dimensional to
/// two-dimensional representation.
///
/// @param matrix the input matrix as a one-dimensional array.
/// @param columns the number of columns in the output matrix.
/// @return the output matrix as a two-dimensional array.
/// @pre the input matrix size must be divisible by the columns count.
std::vector<std::vector<double>>
stack_rows( const std::vector<double> &matrix, size_t columns )
{
    assert( matrix.size() % columns == 0 );

    size_t rows = matrix.size() / columns;

    std::vector<std::vector<double>> result( rows );
    for ( size_t row = 0, ind = 0; row < rows; row++ )
    {
        result[row].resize( columns );
        for ( size_t col = 0; col < columns; col++ )
        {
            result[row][col] = matrix[ind];
            ind++;
        }
    }

    return result;
}

/// Check whether the metadata carries a second calibration to interpolate
/// with. Like the DNG SDK, a second matrix is only used when its illuminant
/// is known; a DNG with a single colour matrix arrives here with illuminant
/// 0 and an all-zero or empty second matrix.
static bool has_second_calibration( const Metadata &metadata )
{
    const auto &second = metadata.calibration[1];
    if ( second.illuminant == 0 || second.XYZ_to_RGB_matrix.size() != 9 )
        return false;

    for ( double value: second.XYZ_to_RGB_matrix )
        if ( value != 0.0 )
            return true;
    return false;
}

/// Find the optimal camera to XYZ transformation matrix using iterative optimization.
/// This function determines the best camera transformation matrix by iteratively
/// searching through Mired values to find the one that minimizes the error between
/// predicted and actual neutral RGB values. It sweeps the Mired range between the
/// two calibration illuminants in fixed steps and interpolates linearly between
/// the two samples where the error changes sign.
///
/// The function interpolates between two calibration matrices based on the estimated
/// optimal Mired value, ensuring accurate color transformations for the given
/// neutral RGB reference values.
///
/// @param metadata Camera metadata containing calibration information and matrices
/// @param neutral_RGB Reference neutral RGB values for optimization
/// @param out_matrix the output matrix to hold the calculated result.
/// @return True on success
/// @pre metadata must contain valid calibration data for the first illuminant.
///      With a single illuminant its matrix is used as is.
bool find_camera_to_XYZ_matrix(
    const Metadata                   &metadata,
    const std::vector<double>        &neutral_RGB,
    std::vector<std::vector<double>> &out_matrix,
    std::string                      &error_message,
    int                               verbosity )
{
    if ( metadata.calibration[0].illuminant == 0 )
    {
        if ( verbosity > 0 )
            std::cerr << "No calibration illuminants were found." << std::endl;
    }
    else if ( neutral_RGB.size() < 3 )
    {
        if ( verbosity > 0 )
            std::cerr << "No neutral RGB values were found." << std::endl;
    }
    else if ( !has_second_calibration( metadata ) )
    {
        // Nothing to interpolate between, the first matrix is used as is.
        if ( verbosity > 1 )
            std::cerr << "Only one calibration was found." << std::endl;
    }
    else
    {
        double cct1 =
            light_source_to_color_temp( metadata.calibration[0].illuminant );
        double cct2 =
            light_source_to_color_temp( metadata.calibration[1].illuminant );

        double mir1 = kelvin_to_mired( cct1 );
        double mir2 = kelvin_to_mired( cct2 );

        double max_mired = kelvin_to_mired( 2000.0 );
        double min_mired = kelvin_to_mired( 50000.0 );

        const std::vector<double> &matrix_start =
            metadata.calibration[0].XYZ_to_RGB_matrix;
        const std::vector<double> &matrix_end =
            metadata.calibration[1].XYZ_to_RGB_matrix;

        double low_mired =
            std::clamp( std::min( mir1, mir2 ), min_mired, max_mired );
        double high_mired =
            std::clamp( std::max( mir1, mir2 ), min_mired, max_mired );
        double mired_step = std::max( 5.0, ( high_mired - low_mired ) / 50.0 );

        double last_mired = 0.0, estimated_mired = 0.0, current_error = 0.0,
               last_error = 0.0, smallest_error = 0.0;
        bool has_last_sample = false;

        // Sample low_mired, then every mired_step up to and including
        // high_mired. An empty range (identical illuminants, or both beyond
        // the same limit) takes no samples and the first matrix is used as
        // is, as before.
        int num_samples = 0;
        if ( high_mired - low_mired > 1e-09 )
        {
            num_samples =
                static_cast<int>( std::ceil(
                    ( high_mired - low_mired ) / mired_step - 1e-09 ) ) +
                1;
        }

        for ( int i = 0; i < num_samples; i++ )
        {
            double current_mired =
                std::min( low_mired + i * mired_step, high_mired );

            std::string                      local_error_message;
            std::vector<std::vector<double>> camera_to_XYZ_matrix;
            if ( !camera_to_XYZ_weighted_matrix(
                     current_mired,
                     mir1,
                     mir2,
                     matrix_start,
                     matrix_end,
                     camera_to_XYZ_matrix,
                     local_error_message ) )
            {
                continue;
            }

            auto neutral_XYZ =
                math::product( camera_to_XYZ_matrix, neutral_RGB );
            auto neutral_mired = XYZ_to_mired( neutral_XYZ );
            current_error      = current_mired - neutral_mired;

            if ( std::fabs( current_error ) <= 1e-09 )
            {
                estimated_mired = current_mired;
                break;
            }
            if ( has_last_sample && current_error * last_error <= 0.0 )
            {
                // The error changed sign since the last valid sample, so the
                // root lies between the two. Interpolate linearly to find it.
                estimated_mired =
                    current_mired - current_error /
                                        ( current_error - last_error ) *
                                        ( current_mired - last_mired );
                break;
            }
            if ( !has_last_sample ||
                 std::fabs( current_error ) < std::fabs( smallest_error ) )
            {
                estimated_mired = current_mired;
                smallest_error  = current_error;
            }

            last_error      = current_error;
            last_mired      = current_mired;
            has_last_sample = true;
        }

        if ( estimated_mired != 0.0 )
        {
            if ( verbosity > 1 )
            {
                std::cerr << "Found illuminant: "
                          << int( mired_to_kelvin( estimated_mired ) ) << "k."
                          << std::endl;
            }

            if ( camera_to_XYZ_weighted_matrix(
                     estimated_mired,
                     mir1,
                     mir2,
                     matrix_start,
                     matrix_end,
                     out_matrix,
                     error_message ) )
            {
                return true;
            }
        }
    }

    // Fallback to the first colour matrix.
    auto XYZ_to_camera_matrix =
        stack_rows( metadata.calibration[0].XYZ_to_RGB_matrix, 3 );
    if ( !math::inverse( XYZ_to_camera_matrix, out_matrix ) )
    {
        error_message = "Failed to find a suitable illuminant.";
        out_matrix.resize( 0 );
        return false;
    }
    return true;
}

/// Convert correlated color temperature to CIE XYZ color values.
/// This function estimates the XYZ color coordinates corresponding to a given
/// correlated color temperature by interpolating between known color temperature
/// points in the Robertson table. It converts the temperature to Mired units
/// and finds the closest match in the pre-computed color temperature data.
///
/// @param cct Correlated color temperature in Kelvin
/// @return Vector of 3 XYZ color values [X, Y, Z]
/// @pre cct should be in the valid range supported by the Robertson table
std::vector<double> color_temperature_to_XYZ( const double &cct )
{

    double              mired = kelvin_to_mired( cct );
    std::vector<double> uv( 2, 1.0 );

    int num_robertson_table = countSize( robertson_uvt_table );
    int i;

    for ( i = 0; i < num_robertson_table; i++ )
    {
        if ( robertson_mired_table[i] >= mired )
            break;
    }

    if ( i <= 0 )
    {
        uv = std::vector<double>(
            robertson_uvt_table[0], robertson_uvt_table[0] + 2 );
    }
    else if ( i >= num_robertson_table )
    {
        uv = std::vector<double>(
            robertson_uvt_table[num_robertson_table - 1],
            robertson_uvt_table[num_robertson_table - 1] + 2 );
    }
    else
    {
        double weight =
            ( mired - robertson_mired_table[i - 1] ) /
            ( robertson_mired_table[i] - robertson_mired_table[i - 1] );

        double u1 = robertson_uvt_table[i][0];
        double v1 = robertson_uvt_table[i][1];

        double u2 = robertson_uvt_table[i - 1][0];
        double v2 = robertson_uvt_table[i - 1][1];

        uv[0] = u1 * weight + u2 * ( 1.0 - weight );
        uv[1] = v1 * weight + v2 * ( 1.0 - weight );
    }

    return math::uv_to_XYZ( uv );
}

/// Calculate RGB to XYZ transformation matrix from chromaticity coordinates.
/// This function constructs a 3×3 transformation matrix that converts RGB values
/// to CIE XYZ color space. It takes the xy chromaticity coordinates for red,
/// green, blue primaries and white point, converts them to XYZ, and then
/// calculates the appropriate scaling factors to ensure proper color reproduction.
///
/// The resulting matrix is used in color space transformations and color
/// adaptation calculations, particularly for converting between different
/// RGB color spaces and the standardized CIE XYZ color space.
///
/// @param chromaticities Array of 4 xy chromaticity coordinates [R, G, B, W]
/// @param out_matrix calculated 3×3 RGB to XYZ matrix
/// @return `true` on success
/// @pre chromaticities must contain exactly 4 xy coordinate pairs
bool matrix_RGB_to_XYZ(
    const double                      chromaticities[][2],
    std::vector<std::vector<double>> &out_matrix )
{
    std::vector<std::vector<double>> primaries_XYZ( 4 );
    for ( size_t i = 0; i < 4; i++ )
    {
        std::vector<double> primary_xy = { chromaticities[i][0],
                                           chromaticities[i][1] };
        primaries_XYZ[i]               = math::xy_to_XYZ( primary_xy );
    }

    std::vector<std::vector<double>> RGB_to_XYZ_matrix( 3 );
    for ( size_t row = 0; row < 3; row++ )
    {
        RGB_to_XYZ_matrix[row].resize( 3 );

        for ( size_t col = 0; col < 3; col++ )
        {
            RGB_to_XYZ_matrix[row][col] = primaries_XYZ[col][row];
        }
    }

    std::vector<std::vector<double>> XYZ_to_RGB_matrix;
    if ( !math::inverse( RGB_to_XYZ_matrix, XYZ_to_RGB_matrix ) )
        return false;

    std::vector<double> white_XYZ = { primaries_XYZ[3][0] / primaries_XYZ[3][1],
                                      1.0,
                                      primaries_XYZ[3][2] /
                                          primaries_XYZ[3][1] };

    std::vector<double> channel_gains =
        math::product( XYZ_to_RGB_matrix, white_XYZ );

    std::vector<std::vector<double>> diag_channel_gains = {
        { channel_gains[0], 0, 0 },
        { 0, channel_gains[1], 0 },
        { 0, 0, channel_gains[2] }
    };

    out_matrix = math::product( RGB_to_XYZ_matrix, diag_channel_gains );

    return true;
}

/// Calculate camera XYZ transformation matrix and white point from metadata.
/// This function computes the camera-to-XYZ transformation matrix and the
/// corresponding white point in XYZ color space. It uses the camera's neutral
/// RGB values to find the optimal transformation matrix through iterative
/// optimization, then calculates the white point either from the neutral RGB
/// values or from the calibration illuminant's color temperature.
///
/// @param metadata Camera metadata containing calibration and exposure information
/// @param out_camera_to_XYZ_matrix Output camera to XYZ transformation matrix
/// @param out_camera_XYZ_white_point Output camera white point in XYZ space
/// @return true on success.
/// @pre metadata must contain valid calibration data and neutral RGB values
bool get_camera_XYZ_matrix_and_white_point(
    const Metadata                   &metadata,
    std::vector<std::vector<double>> &out_camera_to_XYZ_matrix,
    std::vector<double>              &out_camera_XYZ_white_point,
    std::string                      &error_message,
    int                               verbosity )
{

    if ( !find_camera_to_XYZ_matrix(
             metadata,
             metadata.neutral_RGB,
             out_camera_to_XYZ_matrix,
             error_message,
             verbosity ) )
    {
        return false;
    }

    if ( metadata.neutral_RGB.size() > 0 )
    {
        out_camera_XYZ_white_point =
            math::product( out_camera_to_XYZ_matrix, metadata.neutral_RGB );
    }
    else
    {
        out_camera_XYZ_white_point = color_temperature_to_XYZ(
            light_source_to_color_temp( metadata.calibration[0].illuminant ) );
    }

    assert( out_camera_XYZ_white_point.size() == 3 );
    assert( out_camera_XYZ_white_point[1] != 0.0 );

    double scale = 1.0 / out_camera_XYZ_white_point[1];
    out_camera_XYZ_white_point[0] *= scale;
    out_camera_XYZ_white_point[2] *= scale;
    out_camera_XYZ_white_point[1] = 1.0;
    return true;
}

static bool calculate_DNG_CAT_matrix(
    Metadata                         &metadata,
    std::vector<std::vector<double>> &out_matrix,
    std::string                      &error_message,
    int                               verbosity )
{
    std::vector<double>              deviceWhiteV( 3, 1.0 );
    std::vector<std::vector<double>> camera_to_XYZ_matrix;
    std::vector<double>              camera_XYZ_white_point;

    if ( get_camera_XYZ_matrix_and_white_point(
             metadata,
             camera_to_XYZ_matrix,
             camera_XYZ_white_point,
             error_message,
             verbosity ) )
    {
        std::vector<std::vector<double>> output_RGB_to_XYZ_matrix;
        if ( matrix_RGB_to_XYZ( chromaticitiesACES, output_RGB_to_XYZ_matrix ) )
        {
            std::vector<double> output_XYZ_white_point =
                math::product( output_RGB_to_XYZ_matrix, deviceWhiteV );
            out_matrix = math::calculate_CAT(
                camera_XYZ_white_point, output_XYZ_white_point, true );
            return true;
        }
    }

    out_matrix.resize( 0 );
    return false;
}

std::vector<std::vector<double>> MetadataSolver::calculate_CAT_matrix()
{
    std::vector<std::vector<double>> result;
    calculate_DNG_CAT_matrix(
        _metadata, result, last_error_message, verbosity );
    return result;
}

/// Colour space transform from XYZ D60 to ACES
const std::vector<std::vector<double>> &get_XYZ_D60_to_ACES()
{
    // clang-format off
    static const std::vector<std::vector<double>> XYZ_D60_to_ACES = {
        {  1.0498110175, 0.0000000000, -0.0000974845 },
        { -0.4959030231, 1.3733130458,  0.0982400361 },
        {  0.0000000000, 0.0000000000,  0.9912520182 }
    };
    // clang-format on

    return XYZ_D60_to_ACES;
}

static bool calculate_DNG_IDT_matrix(
    Metadata                         &metadata,
    std::vector<std::vector<double>> &out_matrix,
    std::string                      &error_message,
    int                               verbosity )
{
    std::vector<std::vector<double>> camera_to_XYZ_matrix;
    std::vector<double>              camera_XYZ_white_point;

    if ( get_camera_XYZ_matrix_and_white_point(
             metadata,
             camera_to_XYZ_matrix,
             camera_XYZ_white_point,
             error_message,
             verbosity ) )
    {
        assert( camera_to_XYZ_matrix.size() == 3 );
        assert( camera_XYZ_white_point.size() == 3 );

        std::vector<double>              deviceWhiteV( 3, 1.0 );
        std::vector<std::vector<double>> output_RGB_to_XYZ_matrix;
        if ( matrix_RGB_to_XYZ( chromaticitiesACES, output_RGB_to_XYZ_matrix ) )
        {
            std::vector<double> output_XYZ_white_point =
                math::product( output_RGB_to_XYZ_matrix, deviceWhiteV );
            std::vector<std::vector<double>> CAT_matrix = math::calculate_CAT(
                camera_XYZ_white_point, output_XYZ_white_point, true );

            // The camera_to_XYZ_matrix expects camera raw values, but the
            // pixels we get from libraw are white-balanced. Undo the
            // white-balancing as the first step.
            std::vector<std::vector<double>> result(
                3, std::vector<double>( 3 ) );
            result[0][0] = metadata.neutral_RGB[0];
            result[1][1] = metadata.neutral_RGB[1];
            result[2][2] = metadata.neutral_RGB[2];

            result = math::product( camera_to_XYZ_matrix, result );
            result = math::product( CAT_matrix, result );
            result = math::product( get_XYZ_D60_to_ACES(), result );

            out_matrix = result;
            return true;
        }
    }

    out_matrix.resize( 0 );
    return false;
}

std::vector<std::vector<double>> MetadataSolver::calculate_IDT_matrix()
{
    std::vector<std::vector<double>> result;
    calculate_DNG_IDT_matrix(
        _metadata, result, last_error_message, verbosity );
    return result;
}

bool MetadataSolver::calculate_transform()
{
    return calculate_DNG_IDT_matrix(
        _metadata, transform_matrix, last_error_message, verbosity );
}

bool XYZD65Solver::calculate_transform()
{
    // clang-format off
    /// Colour adaptation from D65 to the ACES white point
    static const std::vector<std::vector<double>> D65_to_ACES = {
        {  1.0097583639200136,   0.0050178093846550, -0.0150583890923881 },
        {  0.0036602813378778,   1.0030138169214682, -0.0059802329456400 },
        { -0.00029980928869025, -0.0010516909063250,  0.9282027962747658 }
    };
    // clang-format on

    transform_matrix = math::product( get_XYZ_D60_to_ACES(), D65_to_ACES );
    return true;
}

} // namespace core
} // namespace rta
