// SPDX-License-Identifier: Apache-2.0
// Copyright Contributors to the rawtoaces Project.

#ifdef WIN32
#    define WIN32_LEAN_AND_MEAN
#    include <windows.h>
#endif

#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include "test_utils.h"

#include "../src/cpp/rawtoaces_core/core_math.h"
#include <rawtoaces/rawtoaces_core.h>
#include <OpenImageIO/unittest.h>

#define DATA_PATH "../_deps/rawtoaces_data-src/data/"

void init_Spectrum( rta::core::Spectrum &spectrum )
{
    for ( size_t i = 0; i < spectrum.values.size(); i++ )
        spectrum.values[i] = static_cast<double>( i );
}

void check_Spectrum(
    const rta::core::Spectrum       &spectrum,
    const rta::core::Spectrum::Shape shape =
        rta::core::Spectrum::ReferenceShape )
{
    OIIO_CHECK_EQUAL( spectrum.shape.first, shape.first );
    OIIO_CHECK_EQUAL( spectrum.shape.last, shape.last );
    OIIO_CHECK_EQUAL( spectrum.shape.step, shape.step );
    OIIO_CHECK_EQUAL(
        spectrum.values.size(),
        ( shape.last - shape.first + shape.step ) / shape.step );

    for ( size_t i = 0; i < spectrum.values.size(); i++ )
        OIIO_CHECK_EQUAL( spectrum.values[i], i );
}

void testSpectralData_Spectrum()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    rta::core::Spectrum spectrum1;
    init_Spectrum( spectrum1 );
    check_Spectrum( spectrum1 );

    rta::core::Spectrum spectrum2 = spectrum1;
    check_Spectrum( spectrum2 );

    rta::core::Spectrum::Shape shape = { 20, 50, 10 };
    rta::core::Spectrum        spectrum3( 0, shape );
    init_Spectrum( spectrum3 );
    check_Spectrum( spectrum3, shape );
}

void init_SpectralData( rta::core::SpectralData &data )
{
    data.manufacturer          = "manufacturer";
    data.model                 = "model";
    data.type                  = "type";
    data.description           = "description";
    data.document_creator      = "document_creator";
    data.unique_identifier     = "unique_identifier";
    data.measurement_equipment = "measurement_equipment";
    data.laboratory            = "laboratory";
    data.creation_date         = "creation_date";
    data.comments              = "comments";
    data.license               = "license";
    data.units                 = "units";
    data.reflection_geometry   = "reflection_geometry";
    data.transmission_geometry = "transmission_geometry";
    data.bandwidth_FWHM        = "bandwidth_FWHM";
    data.bandwidth_corrected   = "bandwidth_corrected";

    auto &entry = data.data["main"];
    entry.emplace_back( std::pair<std::string, rta::core::Spectrum>(
        "channel1", rta::core::Spectrum() ) );
    entry.emplace_back( std::pair<std::string, rta::core::Spectrum>(
        "channel2", rta::core::Spectrum() ) );
    init_Spectrum( data["channel1"] );
    init_Spectrum( data["channel2"] );
}

void check_SpectralData( const rta::core::SpectralData &data )
{
    OIIO_CHECK_EQUAL( data.manufacturer, "manufacturer" );
    OIIO_CHECK_EQUAL( data.model, "model" );
    OIIO_CHECK_EQUAL( data.type, "type" );
    OIIO_CHECK_EQUAL( data.description, "description" );
    OIIO_CHECK_EQUAL( data.document_creator, "document_creator" );
    OIIO_CHECK_EQUAL( data.unique_identifier, "unique_identifier" );
    OIIO_CHECK_EQUAL( data.measurement_equipment, "measurement_equipment" );
    OIIO_CHECK_EQUAL( data.laboratory, "laboratory" );
    OIIO_CHECK_EQUAL( data.creation_date, "creation_date" );
    OIIO_CHECK_EQUAL( data.comments, "comments" );
    OIIO_CHECK_EQUAL( data.license, "license" );
    OIIO_CHECK_EQUAL( data.units, "units" );
    OIIO_CHECK_EQUAL( data.reflection_geometry, "reflection_geometry" );
    OIIO_CHECK_EQUAL( data.transmission_geometry, "transmission_geometry" );
    OIIO_CHECK_EQUAL( data.bandwidth_FWHM, "bandwidth_FWHM" );
    OIIO_CHECK_EQUAL( data.bandwidth_corrected, "bandwidth_corrected" );

    OIIO_CHECK_EQUAL( data.data.size(), 1 );
    OIIO_CHECK_EQUAL( data.data.count( "main" ), 1 );
    OIIO_CHECK_EQUAL( data.data.at( "main" ).size(), 2 );
    OIIO_CHECK_EQUAL( data.data.at( "main" )[0].first, "channel1" );
    OIIO_CHECK_EQUAL( data.data.at( "main" )[1].first, "channel2" );

    check_Spectrum( data["channel1"] );
    check_Spectrum( data["channel2"] );
}

void testSpectralData_Properties()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    rta::core::SpectralData data1;
    init_SpectralData( data1 );
    check_SpectralData( data1 );

    rta::core::SpectralData data2 = data1;
    check_SpectralData( data2 );

    rta::core::SpectralData data3( data1 );
    check_SpectralData( data3 );
}

void testSpectralData_LoadSpst()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    std::filesystem::path absolutePath =
        std::filesystem::absolute( DATA_PATH "camera/ARRI_D21_380_780_5.json" );

    rta::core::SpectralData camera;
    bool                    result;

    result = camera.load( absolutePath.string() );
    OIIO_CHECK_ASSERT( result );
    OIIO_CHECK_EQUAL( camera.manufacturer, "ARRI" );
    OIIO_CHECK_EQUAL( camera.model, "D21" );
    OIIO_CHECK_EQUAL( camera.data.size(), 1 );
    OIIO_CHECK_EQUAL( camera.data.count( "main" ), 1 );
    OIIO_CHECK_EQUAL( camera.data.at( "main" ).size(), 3 );
    OIIO_CHECK_EQUAL( camera.data.at( "main" )[0].first, "R" );
    OIIO_CHECK_EQUAL( camera.data.at( "main" )[1].first, "G" );
    OIIO_CHECK_EQUAL( camera.data.at( "main" )[2].first, "B" );

    double rgb[81][3] = { { 0.000188205, 8.59E-05, 9.58E-05 },
                          { 0.000440222, 0.000166118, 0.000258734 },
                          { 0.001561591, 0.00046321, 0.001181466 },
                          { 0.006218858, 0.001314864, 0.006881015 },
                          { 0.022246734, 0.003696276, 0.031937733 },
                          { 0.049120511, 0.00805609, 0.087988515 },
                          { 0.102812947, 0.017241631, 0.216210301 },
                          { 0.105467801, 0.021953991, 0.276918236 },
                          { 0.117352663, 0.028731455, 0.384008295 },
                          { 0.108489774, 0.036438901, 0.498308108 },
                          { 0.078494347, 0.037473311, 0.485933057 },
                          { 0.06542927, 0.047763009, 0.618489235 },
                          { 0.05126662, 0.057989658, 0.696558624 },
                          { 0.038300854, 0.063272391, 0.711794157 },
                          { 0.036088371, 0.078451972, 0.821540625 },
                          { 0.038076306, 0.099730024, 0.918286066 },
                          { 0.036894365, 0.112097767, 0.818615612 },
                          { 0.044395944, 0.156013174, 0.907103055 },
                          { 0.055918682, 0.217501304, 1 },
                          { 0.060307176, 0.238434493, 0.86480047 },
                          { 0.066779015, 0.269670797, 0.878082723 },
                          { 0.074505107, 0.300101812, 0.874303769 },
                          { 0.07562978, 0.290737255, 0.704674036 },
                          { 0.085791103, 0.328330642, 0.628143997 },
                          { 0.108943209, 0.424666004, 0.588816784 },
                          { 0.138099867, 0.523135173, 0.513082855 },
                          { 0.168736396, 0.591697868, 0.436252915 },
                          { 0.220667659, 0.742521719, 0.392230422 },
                          { 0.268662105, 0.832207187, 0.343540362 },
                          { 0.321560163, 0.912162297, 0.312675861 },
                          { 0.37671682, 0.976493082, 0.304109232 },
                          { 0.410777194, 0.973507973, 0.292240658 },
                          { 0.421878401, 1, 0.291164917 },
                          { 0.388993508, 0.931244461, 0.269598208 },
                          { 0.354154608, 0.889356652, 0.248312101 },
                          { 0.34283344, 0.762661473, 0.213286579 },
                          { 0.380725719, 0.693921344, 0.194295275 },
                          { 0.469885563, 0.5991218, 0.170597248 },
                          { 0.599407862, 0.530315531, 0.155055826 },
                          { 0.713821326, 0.418038191, 0.1317383 },
                          { 0.80813316, 0.340043294, 0.116047887 },
                          { 0.939975954, 0.27676007, 0.104954578 },
                          { 1, 0.217867885, 0.093258038 },
                          { 0.956064245, 0.155062572, 0.076556466 },
                          { 0.894704087, 0.11537981, 0.064641572 },
                          { 0.767742902, 0.089103008, 0.053623886 },
                          { 0.798777151, 0.083004112, 0.052099277 },
                          { 0.763111509, 0.075973825, 0.04909842 },
                          { 0.682557924, 0.067551041, 0.044677337 },
                          { 0.56116663, 0.056571832, 0.0382092 },
                          { 0.436680781, 0.045437665, 0.031713716 },
                          { 0.414781937, 0.042487508, 0.030781211 },
                          { 0.380963428, 0.03912278, 0.029786697 },
                          { 0.305406639, 0.032338965, 0.026385578 },
                          { 0.260012751, 0.028342775, 0.02448327 },
                          { 0.191033296, 0.022001542, 0.020646569 },
                          { 0.141171909, 0.017151907, 0.017480635 },
                          { 0.122396106, 0.01528005, 0.015881482 },
                          { 0.102299712, 0.013443924, 0.01414462 },
                          { 0.07855096, 0.011348793, 0.011965207 },
                          { 0.060474144, 0.009399874, 0.009474274 },
                          { 0.041685047, 0.007185144, 0.006997807 },
                          { 0.028123563, 0.005351653, 0.005182991 },
                          { 0.02203961, 0.004473424, 0.004168945 },
                          { 0.017482165, 0.003764279, 0.003387594 },
                          { 0.012357413, 0.002865598, 0.002507749 },
                          { 0.008721969, 0.001999441, 0.001714727 },
                          { 0.006462905, 0.001438107, 0.001233306 },
                          { 0.00454705, 0.001049424, 0.000918575 },
                          { 0.002933579, 0.000695583, 0.000587696 },
                          { 0.00211892, 0.000533403, 0.000436494 },
                          { 0.001499002, 0.000394215, 0.000315097 },
                          { 0.001022687, 0.000293059, 0.000238467 },
                          { 0.000681853, 0.000211926, 0.000168269 },
                          { 0.000561613, 0.000202539, 0.000170632 },
                          { 0.000384839, 0.000125687, 8.94E-05 },
                          { 0.000286597, 0.000104774, 6.92E-05 },
                          { 0.000269169, 0.000138887, 0.000126057 },
                          { 0.000163058, 6.47E-05, 4.57E-05 },
                          { 0.000149065, 7.26E-05, 5.84E-05 },
                          { 3.71E-05, 0.0, 2.70E-06 } };

    const std::string channels[3] = { "R", "G", "B" };

    for ( size_t i = 0; i < 3; i++ )
    {
        const rta::core::Spectrum &spectrum = camera[channels[i]];
        OIIO_CHECK_EQUAL( spectrum.shape.first, 380 );
        OIIO_CHECK_EQUAL( spectrum.shape.last, 780 );
        OIIO_CHECK_EQUAL( spectrum.shape.step, 5 );
        OIIO_CHECK_EQUAL( spectrum.values.size(), 81 );

        for ( size_t j = 0; j < 3; j++ )
        {
            OIIO_CHECK_EQUAL_THRESH( spectrum.values[j], rgb[j][i], 1e-5 );
        }
    }
}

/// Helper template function to test binary operators
/// @param a First input spectrum
/// @param b Second input spectrum
/// @param spectrum_op Function that performs the Spectrum operator
/// @param check_op Function that calculates expected value
template <typename SpectrumOp, typename CheckOp>
void check_binary_operator_result(
    const rta::core::Spectrum &a,
    const rta::core::Spectrum &b,
    SpectrumOp                 spectrum_op,
    CheckOp                    check_op )
{
    rta::core::Spectrum result = spectrum_op( a, b );
    OIIO_CHECK_EQUAL( result.shape.first, a.shape.first );
    OIIO_CHECK_EQUAL( result.shape.last, a.shape.last );
    OIIO_CHECK_EQUAL( result.shape.step, a.shape.step );
    OIIO_CHECK_EQUAL( result.values.size(), a.values.size() );
    for ( size_t i = 0; i < result.values.size(); i++ )
    {
        double expected = check_op( a.values[i], b.values[i] );
        OIIO_CHECK_EQUAL_THRESH( result.values[i], expected, 1e-10 );
    }
}

/// Helper template function to test compound assignment operators
/// @param original The original spectrum before modification
/// @param b Second input spectrum
/// @param spectrum_op Function that performs the Spectrum compound assignment
/// @param check_op Function that calculates expected value
template <typename SpectrumOp, typename CheckOp>
void check_compound_assignment_operator_result(
    const rta::core::Spectrum &original,
    const rta::core::Spectrum &b,
    SpectrumOp                 spectrum_op,
    CheckOp                    check_op )
{
    rta::core::Spectrum  modified   = original;
    rta::core::Spectrum &result_ref = spectrum_op( modified, b );
    OIIO_CHECK_EQUAL(
        &result_ref, &modified ); /// Should return reference to self
    for ( size_t i = 0; i < modified.values.size(); i++ )
    {
        double expected = check_op( original.values[i], b.values[i] );
        OIIO_CHECK_EQUAL_THRESH( modified.values[i], expected, 1e-10 );
    }
}

void testSpectralData_Operators()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    /// Create two spectra with known values for testing
    rta::core::Spectrum a( 2.0 );
    rta::core::Spectrum b( 3.0 );

    /// Initialize with specific values for easier verification
    for ( size_t i = 0; i < a.values.size(); i++ )
    {
        a.values[i] = 2.0 + static_cast<double>( i );
        b.values[i] = 3.0 + static_cast<double>( i ) * 2.0;
    }

    /// Test binary operator+ (addition)
    {
        check_binary_operator_result(
            a,
            b,
            []( const rta::core::Spectrum &x, const rta::core::Spectrum &y ) {
                return x + y;
            },
            []( double x, double y ) { return x + y; } );
    }

    /// Test binary operator- (subtraction)
    {
        check_binary_operator_result(
            a,
            b,
            []( const rta::core::Spectrum &x, const rta::core::Spectrum &y ) {
                return x - y;
            },
            []( double x, double y ) { return x - y; } );
    }

    /// Test binary operator* (multiplication)
    {
        check_binary_operator_result(
            a,
            b,
            []( const rta::core::Spectrum &x, const rta::core::Spectrum &y ) {
                return x * y;
            },
            []( double x, double y ) { return x * y; } );
    }

    /// Test binary operator/ (division)
    {
        check_binary_operator_result(
            a,
            b,
            []( const rta::core::Spectrum &x, const rta::core::Spectrum &y ) {
                return x / y;
            },
            []( double x, double y ) { return x / y; } );
    }

    /// Test compound assignment operator+= (addition)
    {
        check_compound_assignment_operator_result(
            a,
            b,
            []( rta::core::Spectrum &x, const rta::core::Spectrum &y )
                -> rta::core::Spectrum & { return x += y; },
            []( double x, double y ) { return x + y; } );
    }

    /// Test compound assignment operator-= (subtraction)
    {
        check_compound_assignment_operator_result(
            a,
            b,
            []( rta::core::Spectrum &x, const rta::core::Spectrum &y )
                -> rta::core::Spectrum & { return x -= y; },
            []( double x, double y ) { return x - y; } );
    }

    /// Test compound assignment operator*= (multiplication)
    {
        check_compound_assignment_operator_result(
            a,
            b,
            []( rta::core::Spectrum &x, const rta::core::Spectrum &y )
                -> rta::core::Spectrum & { return x *= y; },
            []( double x, double y ) { return x * y; } );
    }

    /// Test compound assignment operator/= (division)
    {
        check_compound_assignment_operator_result(
            a,
            b,
            []( rta::core::Spectrum &x, const rta::core::Spectrum &y )
                -> rta::core::Spectrum & { return x /= y; },
            []( double x, double y ) { return x / y; } );
    }
}

void testSpectralData_ReshapeInterpolation()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    /// Create a spectrum with a different shape that will require interpolation
    /// Source: 380-400 nm with step 10 (so samples at 380, 390, 400)
    /// Target: ReferenceShape 380-780 nm with step 5 (so samples at 380, 385, 390, 395, 400, ...)
    /// This will trigger interpolation at 385 (between 380 and 390) and 395 (between 390 and 400)
    rta::core::Spectrum::Shape source_shape = { 380, 400, 10 };
    rta::core::Spectrum        spectrum( 0.0, source_shape );

    /// Set known values
    spectrum.values[0] = 10.0; /// Value at 380 nm
    spectrum.values[1] = 20.0; /// Value at 390 nm
    spectrum.values[2] = 30.0; /// Value at 400 nm

    /// Verify initial shape
    OIIO_CHECK_EQUAL( spectrum.shape.first, 380 );
    OIIO_CHECK_EQUAL( spectrum.shape.last, 400 );
    OIIO_CHECK_EQUAL( spectrum.shape.step, 10 );
    OIIO_CHECK_EQUAL( spectrum.values.size(), 3 );

    /// Reshape to ReferenceShape (380-780, step 5)
    spectrum.reshape();

    /// Verify shape changed to ReferenceShape
    OIIO_CHECK_EQUAL( spectrum.shape.first, 380 );
    OIIO_CHECK_EQUAL( spectrum.shape.last, 780 );
    OIIO_CHECK_EQUAL( spectrum.shape.step, 5 );
    OIIO_CHECK_EQUAL(
        spectrum.values.size(),
        ( 780 - 380 + 5 ) / 5 ); /// Should be 81 samples

    /// Test exact matches (no interpolation needed)
    OIIO_CHECK_EQUAL_THRESH(
        spectrum.values[0], 10.0, 1e-10 ); /// 380 nm - exact match
    OIIO_CHECK_EQUAL_THRESH(
        spectrum.values[2], 20.0, 1e-10 ); /// 390 nm - exact match
    OIIO_CHECK_EQUAL_THRESH(
        spectrum.values[4], 30.0, 1e-10 ); /// 400 nm - exact match

    /// Test interpolation at 385 nm (between 380 and 390)
    /// ratio = (385 - 380) / (390 - 380) = 5 / 10 = 0.5
    /// expected = 10.0 * (1.0 - 0.5) + 20.0 * 0.5 = 15.0
    double expected_385 = 10.0 * ( 1.0 - 0.5 ) + 20.0 * 0.5;
    OIIO_CHECK_EQUAL_THRESH( spectrum.values[1], expected_385, 1e-10 );

    /// Test interpolation at 395 nm (between 390 and 400)
    /// ratio = (395 - 390) / (400 - 390) = 5 / 10 = 0.5
    /// expected = 20.0 * (1.0 - 0.5) + 30.0 * 0.5 = 25.0
    double expected_395 = 20.0 * ( 1.0 - 0.5 ) + 30.0 * 0.5;
    OIIO_CHECK_EQUAL_THRESH( spectrum.values[3], expected_395, 1e-10 );

    /// Test a more complex interpolation case with non-0.5 ratio
    /// Create another spectrum with step 15 to get more interesting ratios
    rta::core::Spectrum::Shape source_shape2 = { 380, 410, 15 };
    rta::core::Spectrum        spectrum2( 0.0, source_shape2 );

    /// Set values: [100.0, 200.0, 300.0] at wavelengths 380, 395, 410
    spectrum2.values[0] = 100.0; /// Value at 380 nm
    spectrum2.values[1] = 200.0; /// Value at 395 nm
    spectrum2.values[2] = 300.0; /// Value at 410 nm

    spectrum2.reshape();

    /// Test interpolation at 390 nm (between 380 and 395)
    /// ratio = (390 - 380) / (395 - 380) = 10 / 15 = 2/3 ≈ 0.6667
    /// expected = 100.0 * (1/3) + 200.0 * (2/3)
    ///          = 100/3 + 400/3 = 500/3 ≈ 166.6667
    double ratio_390    = ( 390.0 - 380.0 ) / ( 395.0 - 380.0 );
    double expected_390 = 100.0 * ( 1.0 - ratio_390 ) + 200.0 * ratio_390;
    OIIO_CHECK_EQUAL_THRESH(
        spectrum2.values[2], expected_390, 1e-10 ); /// Index 2 = 390 nm
}

void testSpectralData_ReshapeBeforeSourceRange()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    /// Test the case where source spectrum starts after ReferenceShape first wavelength
    /// Source: 400-450 nm with step 10 (so samples at 400, 410, 420, 430, 440, 450)
    /// Target: ReferenceShape 380-780 nm with step 5
    /// For wavelengths 380, 385, 390, 395 nm, we haven't reached source range yet,
    /// so we copy the first source value (values[0])
    rta::core::Spectrum::Shape source_shape = { 400, 450, 10 };
    rta::core::Spectrum        spectrum( 0.0, source_shape );

    /// Set known values
    spectrum.values[0] = 100.0; /// Value at 400 nm
    spectrum.values[1] = 200.0; /// Value at 410 nm
    spectrum.values[2] = 300.0; /// Value at 420 nm
    spectrum.values[3] = 400.0; /// Value at 430 nm
    spectrum.values[4] = 500.0; /// Value at 440 nm
    spectrum.values[5] = 600.0; /// Value at 450 nm

    /// Verify initial shape
    OIIO_CHECK_EQUAL( spectrum.shape.first, 400 );
    OIIO_CHECK_EQUAL( spectrum.shape.last, 450 );
    OIIO_CHECK_EQUAL( spectrum.shape.step, 10 );
    OIIO_CHECK_EQUAL( spectrum.values.size(), 6 );

    /// Reshape to ReferenceShape (380-780, step 5)
    spectrum.reshape();

    /// Verify shape changed to ReferenceShape
    OIIO_CHECK_EQUAL( spectrum.shape.first, 380 );
    OIIO_CHECK_EQUAL( spectrum.shape.last, 780 );
    OIIO_CHECK_EQUAL( spectrum.shape.step, 5 );
    OIIO_CHECK_EQUAL(
        spectrum.values.size(),
        ( 780 - 380 + 5 ) / 5 ); /// Should be 81 samples

    /// Test that wavelengths before source range (380, 385, 390, 395) get first source value
    /// These should all copy values[0] = 100.0 because wl_src (400) > wl_dst
    OIIO_CHECK_EQUAL_THRESH(
        spectrum.values[0], 100.0, 1e-10 ); /// 380 nm - before source range
    OIIO_CHECK_EQUAL_THRESH(
        spectrum.values[1], 100.0, 1e-10 ); /// 385 nm - before source range
    OIIO_CHECK_EQUAL_THRESH(
        spectrum.values[2], 100.0, 1e-10 ); /// 390 nm - before source range
    OIIO_CHECK_EQUAL_THRESH(
        spectrum.values[3], 100.0, 1e-10 ); /// 395 nm - before source range

    /// Test exact match at 400 nm (first source wavelength)
    OIIO_CHECK_EQUAL_THRESH(
        spectrum.values[4], 100.0, 1e-10 ); /// 400 nm - exact match

    /// Test exact match at 410 nm
    OIIO_CHECK_EQUAL_THRESH(
        spectrum.values[6], 200.0, 1e-10 ); /// 410 nm - exact match

    /// Test exact match at 420 nm
    OIIO_CHECK_EQUAL_THRESH(
        spectrum.values[8], 300.0, 1e-10 ); /// 420 nm - exact match
}

void testSpectralData_Max()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    /// Test max() function with empty spectrum
    /// Create an empty spectrum using EmptyShape
    rta::core::Spectrum empty_spectrum( 0.0, rta::core::Spectrum::EmptyShape );

    /// Verify it's empty
    OIIO_CHECK_EQUAL( empty_spectrum.values.size(), 0 );
    OIIO_CHECK_EQUAL( empty_spectrum.shape.first, 0 );
    OIIO_CHECK_EQUAL( empty_spectrum.shape.last, 0 );
    OIIO_CHECK_EQUAL( empty_spectrum.shape.step, 0 );

    /// Test that max() returns 0 for empty spectrum
    double max_value = empty_spectrum.max();
    OIIO_CHECK_EQUAL( max_value, 0.0 );

    /// Also test with a non-empty spectrum to ensure max() works correctly
    rta::core::Spectrum non_empty( 0.0 );
    non_empty.values[0] = 5.0;
    non_empty.values[1] = 10.0;
    non_empty.values[2] = 3.0;
    non_empty.values[3] = 15.0;
    non_empty.values[4] = 7.0;

    double max_value_non_empty = non_empty.max();
    OIIO_CHECK_EQUAL( max_value_non_empty, 15.0 );
}

void testSpectralData_LoadFileNotFound()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    /// Test load() function with a non-existent file
    rta::core::SpectralData data;
    std::string non_existent_path = "/nonexistent/path/to/file.json";

    /// Capture stderr output
    std::string error_message;
    bool        result = data.load( non_existent_path, true, &error_message );

    OIIO_CHECK_EQUAL(
        result, false ); // Should return false for non-existent file

    /// Verify error message was printed
    std::string expected_error =
        "Failed to open file " + non_existent_path + ".";
    OIIO_CHECK_EQUAL( error_message, expected_error );

    /// Verify data was reset (all fields should be empty)
    OIIO_CHECK_EQUAL( data.manufacturer, "" );
    OIIO_CHECK_EQUAL( data.model, "" );
    OIIO_CHECK_EQUAL( data.data.size(), 0 );
}

void testSpectralData_LoadInconsistentWavelengthStep()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    rta::core::SpectralData data;
    TestDirectory           test_dir;
    nlohmann::json          data_main_override = { { "400", { 0.1 } },
                                                   { "405", { 0.2 } },
                                                   { "411", { 0.3 } } };
    std::string             temp_path          = test_dir.create_test_data_file(
        "camera",
        { { "schema_version", "1.0.0" } },
        nlohmann::json::array( { "R" } ),
        data_main_override );

    std::string error_message;
    bool        result = data.load( temp_path, true, &error_message );
    OIIO_CHECK_EQUAL( result, false );

    std::string expected_error = "Inconsistent wavelength step detected in " +
                                 temp_path + ". Expected: 5, got: 6.";
    OIIO_CHECK_EQUAL( error_message, expected_error );
}

/// Writes spectral data into a file. Each set maps to the wavelengths, as
/// spelled in the file, and the values of its only channel.
static void write_spectral_data(
    const TestFile &file,
    const std::map<std::string, std::vector<std::pair<std::string, double>>>
        &sets )
{
    nlohmann::json json;
    json["header"]["schema_version"] = "1.0.0";
    for ( const auto &[name, samples]: sets )
    {
        json["spectral_data"]["index"][name] = { "power" };
        for ( const auto &[wavelength, value]: samples )
            json["spectral_data"]["data"][name][wavelength] = { value };
    }
    file.write( json.dump() );
}

/// Each data set of a file has its own range and step.
void testSpectralData_LoadMultipleSets()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    TestDirectory test_dir;
    TestFile      file( test_dir.path(), "multiple_sets.json" );
    write_spectral_data(
        file,
        { { "main", { { "400", 1 }, { "405", 2 }, { "410", 3 } } },
          { "other", { { "500", 4 }, { "510", 5 } } } } );

    rta::core::SpectralData data;
    std::string             error_message;
    OIIO_CHECK_ASSERT( data.load( file.path(), false, &error_message ) );
    OIIO_CHECK_EQUAL( error_message, "" );

    const auto &main_spectrum = data.get( "main", "power" );
    OIIO_CHECK_ASSERT(
        ( main_spectrum.shape ==
          rta::core::Spectrum::Shape{ 400.0f, 410.0f, 5.0f } ) );
    OIIO_CHECK_ASSERT(
        ( main_spectrum.values == std::vector<double>{ 1, 2, 3 } ) );

    const auto &other_spectrum = data.get( "other", "power" );
    OIIO_CHECK_ASSERT(
        ( other_spectrum.shape ==
          rta::core::Spectrum::Shape{ 500.0f, 510.0f, 10.0f } ) );
    OIIO_CHECK_ASSERT(
        ( other_spectrum.values == std::vector<double>{ 4, 5 } ) );
}

/// Wavelengths must be ordered as numbers, not as strings.
void testSpectralData_LoadInfraredWavelengths()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    TestDirectory test_dir;
    TestFile      file( test_dir.path(), "infrared.json" );

    std::vector<std::pair<std::string, double>> samples;
    for ( int wavelength = 380; wavelength <= 1100; wavelength += 5 )
        samples.emplace_back( std::to_string( wavelength ), wavelength );
    write_spectral_data( file, { { "main", samples } } );

    rta::core::SpectralData data;
    std::string             error_message;
    OIIO_CHECK_ASSERT( data.load( file.path(), false, &error_message ) );
    OIIO_CHECK_EQUAL( error_message, "" );

    const auto &spectrum = data["power"];
    OIIO_CHECK_ASSERT(
        ( spectrum.shape ==
          rta::core::Spectrum::Shape{ 380.0f, 1100.0f, 5.0f } ) );
    OIIO_CHECK_EQUAL( spectrum.values.size(), 145 );
    OIIO_CHECK_EQUAL( spectrum.values.front(), 380.0 );
    OIIO_CHECK_EQUAL( spectrum.values.back(), 1100.0 );
}

/// Steps like 0.1 can not be represented exactly, but are still regular.
void testSpectralData_LoadFractionalStep()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    TestDirectory test_dir;
    TestFile      file( test_dir.path(), "fractional.json" );

    std::vector<std::pair<std::string, double>> samples;
    for ( int i = 3800; i <= 7800; i++ )
        samples.emplace_back(
            std::to_string( i / 10 ) + "." + std::to_string( i % 10 ),
            i / 10.0 );
    write_spectral_data( file, { { "main", samples } } );

    rta::core::SpectralData data;
    std::string             error_message;
    OIIO_CHECK_ASSERT( data.load( file.path(), true, &error_message ) );
    OIIO_CHECK_EQUAL( error_message, "" );

    // The values are equal to the wavelength, and must be after resampling.
    const auto &spectrum = data["power"];
    OIIO_CHECK_EQUAL( spectrum.values.size(), 81 );
    for ( size_t i = 0; i < spectrum.values.size(); i++ )
        OIIO_CHECK_EQUAL_THRESH( spectrum.values[i], 380.0 + i * 5.0, 1e-3 );
}

void testSpectralData_LoadInvalidJson()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    rta::core::SpectralData data;
    TestDirectory           test_dir;
    TestFile temp_file( test_dir.path(), "invalid_spectral.json" );
    temp_file.write( "{ invalid json" );

    std::string error_message;
    bool        result = data.load( temp_file.path(), true, &error_message );

    OIIO_CHECK_EQUAL( result, false );
    ASSERT_CONTAINS(
        error_message,
        "Error: JSON parsing of " + temp_file.path() + " failed with error:" );
}

void testSpectralData_LoadJsonTypeError()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    rta::core::SpectralData data;
    TestDirectory           test_dir;

    std::string temp_path = test_dir.create_test_data_file(
        "camera",
        true // Should be an object, but here boolean to cause type error
    );

    std::string error_message;
    bool        result = data.load( temp_path, true, &error_message );
    OIIO_CHECK_EQUAL( result, false );
    ASSERT_CONTAINS( error_message, "type_error" );
}

void testSpectralData_GetUnknownSetThrows()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    rta::core::SpectralData data;
    init_SpectralData( data );

    try
    {
        data.get( "unknown_set", "R" );
        OIIO_CHECK_ASSERT( false );
    }
    catch ( const std::invalid_argument &e )
    {
        OIIO_CHECK_EQUAL(
            std::string( e.what() ),
            "The requested data set 'unknown_set' not found in spectral data." );
    }
}

void testSpectralData_GetUnknownChannelThrows()
{
    std::cout << std::endl << __FUNCTION__ << std::endl;

    rta::core::SpectralData data;
    init_SpectralData( data );

    try
    {
        data.get( "main", "unknown_channel" );
        OIIO_CHECK_ASSERT( false );
    }
    catch ( const std::invalid_argument &e )
    {
        OIIO_CHECK_EQUAL(
            std::string( e.what() ),
            "The requested channel 'unknown_channel' not found in the data set 'main' of spectral data." );
    }
}

int main( int, char ** )
{
    testSpectralData_Spectrum();
    testSpectralData_Properties();
    testSpectralData_LoadSpst();
    testSpectralData_Operators();
    testSpectralData_ReshapeInterpolation();
    testSpectralData_ReshapeBeforeSourceRange();
    testSpectralData_Max();
    testSpectralData_LoadFileNotFound();
    testSpectralData_LoadInconsistentWavelengthStep();
    testSpectralData_LoadMultipleSets();
    testSpectralData_LoadInfraredWavelengths();
    testSpectralData_LoadFractionalStep();
    testSpectralData_LoadInvalidJson();
    testSpectralData_LoadJsonTypeError();
    testSpectralData_GetUnknownSetThrows();
    testSpectralData_GetUnknownChannelThrows();

    return unit_test_failures;
}
