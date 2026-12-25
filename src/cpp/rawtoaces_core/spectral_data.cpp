// SPDX-License-Identifier: Apache-2.0
// Copyright Contributors to the rawtoaces Project.

#include <rawtoaces/spectral_data.h>
#include "../misc/helpers.h"

#include <algorithm>
#include <assert.h>
#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>
#include <nlohmann/json.hpp>

namespace rta
{
namespace core
{

bool Spectrum::Shape::operator==( const Spectrum::Shape &shape ) const
{
    return first == shape.first && last == shape.last && step == shape.step;
}

Spectrum::Spectrum( double value, const Shape &reference_shape )
    : shape( reference_shape )
{
    if ( shape.step > 0 )
        values.resize(
            static_cast<size_t>(
                ( shape.last - shape.first + shape.step ) / shape.step ),
            value );
}

template <typename Val_or_Ref, typename F>
static Val_or_Ref op( Val_or_Ref lhs, const Spectrum &rhs, F func )
{
    assert( lhs.shape == rhs.shape );
    assert( lhs.values.size() == rhs.values.size() );

    auto l = lhs.values.begin();
    auto r = rhs.values.begin();
    while ( l != lhs.values.end() )
        *l++ = func( *l, *r++ );
    return lhs;
}

Spectrum operator+( Spectrum lhs, const Spectrum &rhs )
{
    return op<Spectrum>( lhs, rhs, std::plus<double>() );
} // LCOV_EXCL_LINE - bug in coverage tool

Spectrum operator-( Spectrum lhs, const Spectrum &rhs )
{
    return op<Spectrum>( lhs, rhs, std::minus<double>() );
} // LCOV_EXCL_LINE - bug in coverage tool

Spectrum operator*( Spectrum lhs, const Spectrum &rhs )
{
    return op<Spectrum>( lhs, rhs, std::multiplies<double>() );
} // LCOV_EXCL_LINE - bug in coverage tool

Spectrum operator/( Spectrum lhs, const Spectrum &rhs )
{
    return op<Spectrum>( lhs, rhs, std::divides<double>() );
} // LCOV_EXCL_LINE - bug in coverage tool

Spectrum &Spectrum::operator+=( const Spectrum &rhs )
{
    return op<Spectrum &>( *this, rhs, std::plus<double>() );
}

Spectrum &Spectrum::operator-=( const Spectrum &rhs )
{
    return op<Spectrum &>( *this, rhs, std::minus<double>() );
}

Spectrum &Spectrum::operator*=( const Spectrum &rhs )
{
    return op<Spectrum &>( *this, rhs, std::multiplies<double>() );
}

Spectrum &Spectrum::operator/=( const Spectrum &rhs )
{
    return op<Spectrum &>( *this, rhs, std::divides<double>() );
}

void Spectrum::reshape()
{
    if ( shape == ReferenceShape )
        return;

    std::vector<double> temp;
    size_t              src = 0;

    double wl_src_first = static_cast<double>( shape.first );
    double wl_src_step  = static_cast<double>( shape.step );

    double wl_dst_first = static_cast<double>( ReferenceShape.first );
    double wl_dst_last  = static_cast<double>( ReferenceShape.last );
    double wl_dst_step  = static_cast<double>( ReferenceShape.step );

    double wl_src = wl_src_first;
    double wl_dst = wl_dst_first;

    while ( wl_dst <= wl_dst_last )
    {
        if ( wl_src < wl_dst )
        {
            if ( src < values.size() - 1 )
            {
                double next_wl_src = wl_src_first + wl_src_step * ( src + 1 );
                if ( next_wl_src <= wl_dst )
                {
                    // The next source wavelength is still not big enough,
                    // advancing.
                    src++;
                    wl_src = next_wl_src;
                }
                else
                {
                    // The target wavelength is between two source samples,
                    // linearly interpolating.
                    double ratio =
                        ( wl_dst - wl_src ) / ( next_wl_src - wl_src );
                    double vv =
                        values[src] * ( 1.0 - ratio ) + values[src + 1] * ratio;
                    temp.push_back( vv );
                    wl_dst = wl_dst_first + wl_dst_step * temp.size();
                }
            }
            else
            {
                // We have passed all available source samples,
                // copying the last sample.
                temp.push_back( values[src] );
                wl_dst = wl_dst_first + wl_dst_step * temp.size();
            }
        }
        else if ( wl_src == wl_dst )
        {
            // Found an exact match, just copy it over.
            temp.push_back( values[src] );
            wl_dst = wl_dst_first + wl_dst_step * temp.size();
        }
        else
        {
            // Haven't reached the available source range yet, advancing.
            temp.push_back( values[src] );
            wl_dst = wl_dst_first + wl_dst_step * temp.size();
        }
    }

    values = temp;
    shape  = ReferenceShape;
}

double Spectrum::integrate() const
{
    double result = 0;
    for ( auto &v: values )
        result += v;
    return result;
}

double Spectrum::max() const
{
    if ( values.empty() )
        return 0;
    return *std::max_element( values.begin(), values.end() );
}

inline void
parse_string( nlohmann::json &j, std::string &dst, const std::string &key )
{
    assert( !key.empty() );

    auto &v = j[key];
    if ( v.is_null() )
        dst = "";
    else
        dst = v;
}

bool SpectralData::load(
    const std::string &path, bool reshape, std::string *error_message )
{
    // Reset all in case the object has been initialised before.
    manufacturer.erase();
    model.erase();
    type.erase();
    description.erase();
    document_creator.erase();
    unique_identifier.erase();
    measurement_equipment.erase();
    laboratory.erase();
    creation_date.erase();
    comments.erase();
    license.erase();
    units.erase();
    reflection_geometry.erase();
    transmission_geometry.erase();
    bandwidth_FWHM.erase();
    bandwidth_corrected.erase();
    data.clear();

    try
    {
        std::ifstream i( path );
        if ( !i.is_open() )
        {
            if ( error_message != nullptr )
            {
                *error_message = "Failed to open file " + path + ".";
            }
            return false;
        }
        nlohmann::json file_data = nlohmann::json::parse( i );

        nlohmann::json &h = file_data["header"];
        parse_string( h, manufacturer, "manufacturer" );
        parse_string( h, model, "model" );
        parse_string( h, type, "type" );
        parse_string( h, description, "description" );
        parse_string( h, document_creator, "document_creator" );
        parse_string( h, unique_identifier, "unique_identifier" );
        parse_string( h, measurement_equipment, "measurement_equipment" );
        parse_string( h, laboratory, "laboratory" );
        parse_string( h, creation_date, "document_creation_date" );
        parse_string( h, comments, "comments" );
        parse_string( h, license, "license" );

        // The schema version 1.0.0 replaces 'header/illuminant' with
        // 'header/type' in the illuminant files. If both are present, the type
        // takes precedence.
        if ( type.empty() )
        {
            std::string schema_version;
            parse_string( h, schema_version, "schema_version" );
            if ( schema_version == "0.1.0" )
            {
                parse_string( h, type, "illuminant" );
            }
        }

        nlohmann::json &d = file_data["spectral_data"];
        parse_string( d, units, "units" );
        parse_string( d, reflection_geometry, "reflection_geometry" );
        parse_string( d, transmission_geometry, "transmission_geometry" );
        parse_string( d, bandwidth_FWHM, "bandwidth_FWHM" );
        parse_string( d, bandwidth_corrected, "bandwidth_corrected" );

        nlohmann::json spectral_index = file_data["spectral_data"]["index"];

        for ( auto &[set_name, set_channels]: spectral_index.items() )
        {
            auto set_entry =
                data.emplace( set_name, SpectralData::SpectralSet() ).first;

            for ( auto channel_name: set_channels )
            {
                set_entry->second.emplace_back( SpectralData::SpectralChannel(
                    channel_name, Spectrum( 0, Spectrum::EmptyShape ) ) );
            }
        }

        nlohmann::json spectral_data = file_data["spectral_data"]["data"];

        for ( auto &[set_name, set_values]: spectral_data.items() )
        {
            auto &set_entry = data[set_name];

            // The JSON keys are sorted as strings, which puts "1000" before
            // "380". Collect the samples and sort them by the wavelength.
            std::vector<std::pair<float, const nlohmann::json *>> samples;
            for ( const auto &[bin_wavelength, bin_values]: set_values.items() )
            {
                float this_wavelength = 0.0f;
                if ( !rta::helpers::parse_float(
                         bin_wavelength, this_wavelength ) )
                {
                    if ( error_message != nullptr )
                    {
                        *error_message = "Error: Failed to parse wavelength '" +
                                         bin_wavelength + "' in " + path + ".";
                    }
                    return false;
                }
                samples.emplace_back( this_wavelength, &bin_values );
            }
            std::sort(
                samples.begin(),
                samples.end(),
                []( const auto &a, const auto &b ) {
                    return a.first < b.first;
                } );

            // Each data set can have its own range and step.
            core::Spectrum::Shape shape;
            if ( !samples.empty() )
            {
                shape.first = samples.front().first;
                shape.last  = samples.back().first;
            }

            if ( samples.size() > 1 )
            {
                // Fractional wavelengths like 380.1 are not exact in binary
                // floating point, so the steps are never exactly the same.
                constexpr float tolerance  = 1e-3f;
                const float     first_step = samples[1].first - shape.first;
                for ( size_t i = 1; i < samples.size(); i++ )
                {
                    float step = samples[i].first - samples[i - 1].first;
                    if ( step <= 0.0f ||
                         std::abs( step - first_step ) > tolerance )
                    {
                        if ( error_message != nullptr )
                        {
                            std::stringstream stream;
                            stream << "Inconsistent wavelength "
                                   << "step detected in " << path
                                   << ". Expected: " << first_step
                                   << ", got: " << step << ".";
                            *error_message = stream.str();
                        }
                        return false;
                    }
                }

                // More accurate than the difference between two samples.
                shape.step = ( shape.last - shape.first ) /
                             static_cast<float>( samples.size() - 1 );
            }

            for ( size_t i = 0; i < set_entry.size(); i++ )
            {
                Spectrum &spectrum = set_entry[i].second;
                for ( const auto &[wavelength, values]: samples )
                    spectrum.values.push_back( values->at( i ) );

                spectrum.shape = shape;
                if ( reshape && !samples.empty() )
                    spectrum.reshape();
            }
        }
    }
    catch ( nlohmann::detail::parse_error &error )
    {
        if ( error_message != nullptr )
        {
            *error_message = "Error: JSON parsing of " + path +
                             " failed with error: " + error.what() + ".";
        }
        return false;
    }
    catch ( const std::exception &error )
    {
        if ( error_message != nullptr )
        {
            *error_message = "Error: JSON parsing of " + path +
                             " failed with error: " + error.what() + ".";
        }
        return false;
    }

    return true;
}

Spectrum &SpectralData::get( std::string set_name, std::string channel_name )
{
    if ( data.count( set_name ) != 1 )
    {
        throw std::invalid_argument(
            "The requested data set '" + set_name +
            "' not found in spectral data." );
    }

    auto &set_data = data.at( set_name );
    auto  it       = std::find_if(
        set_data.begin(),
        set_data.end(),
        [&]( const SpectralData::SpectralChannel &x ) {
            return x.first == channel_name;
        } );
    if ( it == set_data.end() )
    {
        throw std::invalid_argument(
            "The requested channel '" + channel_name +
            "' not found in the data set '" + set_name +
            "' of spectral data." );
    }
    return it->second;
} // LCOV_EXCL_LINE - bug in coverage tool

const Spectrum &
SpectralData::get( std::string set_name, std::string channel_name ) const
{
    assert( data.count( set_name ) == 1 );

    const auto &set_data = data.at( set_name );
    auto        it       = std::find_if(
        set_data.begin(),
        set_data.end(),
        [&]( const SpectralData::SpectralChannel &x ) {
            return x.first == channel_name;
        } );
    return it->second;
}

Spectrum &SpectralData::operator[]( std::string name )
{
    return get( "main", name );
} // LCOV_EXCL_LINE - bug in coverage tool

const Spectrum &SpectralData::operator[]( std::string name ) const
{
    return get( "main", name );
} // LCOV_EXCL_LINE - bug in coverage tool

} // namespace core
} // namespace rta
