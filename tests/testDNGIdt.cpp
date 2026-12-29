// SPDX-License-Identifier: Apache-2.0
// Copyright Contributors to the rawtoaces Project.

#include <filesystem>
#include <OpenImageIO/unittest.h>

#include <rawtoaces/rawtoaces_core.h>
#include "../src/cpp/rawtoaces_core/define.h"
#include "../src/cpp/rawtoaces_core/core_math.h"
#include "../src/cpp/rawtoaces_core/rawtoaces_core_priv.h"
#include "test_utils.h"
#include "../src/cpp/misc/pragma.h"

void testIDT_CcttoMired()
{
    double cct_kelvin = 6500.0;
    double mired      = rta::core::kelvin_to_mired( cct_kelvin );
    OIIO_CHECK_EQUAL_THRESH( mired, 153.8461538462, 1e-5 );
}

void testIDT_RobertsonLength()
{
    double              uv[]  = { 0.2042589852, 0.3196233991 };
    double              uvt[] = { 0.1800600000, 0.2635200000, -0.2434100000 };
    std::vector<double> uvVector( uv, uv + 2 );
    std::vector<double> uvtVector( uvt, uvt + 3 );
    double rLength = rta::core::robertson_length( uvVector, uvtVector );
    OIIO_CHECK_EQUAL_THRESH( rLength, 0.060234937, 1e-5 );
}

void testIDT_LightSourceToColorTemp()
{
    unsigned short tag = 17;
    double         ct  = rta::core::light_source_to_color_temp( tag );
    OIIO_CHECK_EQUAL_THRESH( ct, 2856.0, 1e-5 );
}

void testIDT_LightSourceToColorTemp_AllStandardTags()
{
    const std::vector<std::pair<unsigned short, double>> expected = {
        { 1, 5500 },  { 2, 3500 },  { 3, 3400 },  { 4, 5500 },  { 9, 5500 },
        { 10, 5550 }, { 11, 7500 }, { 12, 6400 }, { 13, 5050 }, { 14, 4150 },
        { 15, 3525 }, { 16, 2925 }, { 17, 2856 }, { 18, 4874 }, { 19, 6774 },
        { 20, 5500 }, { 21, 6500 }, { 22, 7500 }, { 23, 5000 }, { 24, 3200 }
    };

    for ( const auto &[tag, temperature]: expected )
        OIIO_CHECK_EQUAL(
            rta::core::light_source_to_color_temp( tag ), temperature );
}

void testIDT_LightSourceToColorTemp_Extended()
{
    /// Test extended value (tag >= 32768): tag 32768 should return 0.0
    unsigned short tag = 32768;
    double         ct  = rta::core::light_source_to_color_temp( tag );
    OIIO_CHECK_EQUAL_THRESH( ct, 0.0, 1e-5 );

    /// Test extended value: tag 37768 (32768 + 5000) should return 5000.0
    tag = 37768;
    ct  = rta::core::light_source_to_color_temp( tag );
    OIIO_CHECK_EQUAL_THRESH( ct, 5000.0, 1e-5 );

    /// Test extended value: tag 40000 (32768 + 7232) should return 7232.0
    tag = 40000;
    ct  = rta::core::light_source_to_color_temp( tag );
    OIIO_CHECK_EQUAL_THRESH( ct, 7232.0, 1e-5 );
}

void testIDT_LightSourceToColorTemp_Default()
{
    /// Test unknown tag values fall back to daylight default (5500K).
    unsigned short tag = 999;
    double         ct  = rta::core::light_source_to_color_temp( tag );
    OIIO_CHECK_EQUAL_THRESH( ct, 5500.0, 1e-5 );
}

static const std::vector<double> k_calibration_0_xyz_to_rgb = {
    1.3119699954986572,   -0.49678999185562134, 0.011559999547898769,
    -0.41723001003265381, 1.4423700571060181,   0.045279998332262039,
    0.067230001091957092, 0.21709999442100525,  0.72650998830795288
};

static const std::vector<double> k_calibration_1_xyz_to_rgb = {
    1.0088499784469604,    -0.27351000905036926, -0.082580000162124634,
    -0.48996999859809875,  1.3444099426269531,   0.11174000054597855,
    -0.064060002565383911, 0.32997000217437744,  0.5391700267791748
};

static const std::vector<double> k_identity_xyz_to_rgb = { 1.0, 0.0, 0.0,
                                                           0.0, 1.0, 0.0,
                                                           0.0, 0.0, 1.0 };

void testIDT_XYZToMired()
{
    /// Well inside the clamped range: 179.7053420705 mired is 5564.6648479019K.
    double              XYZ[3] = { 0.9731171910, 1.0174927152, 0.9498565880 };
    std::vector<double> XYZVector( XYZ, XYZ + 3 );
    double              mired = rta::core::XYZ_to_mired( XYZVector );

    OIIO_CHECK_EQUAL_THRESH( mired, 179.7053420705, 1e-5 );
}

void testIDT_XYZToMired_LowerClamp()
{
    /// UV exactly at the first Robertson entry should clamp to 20 mired (50000K).
    const double        huge_cct = 1.0e16;
    std::vector<double> XYZ   = rta::core::color_temperature_to_XYZ( huge_cct );
    double              mired = rta::core::XYZ_to_mired( XYZ );

    OIIO_CHECK_EQUAL_THRESH( mired, 20.0, 1e-5 );
}

void testIDT_XYZToMired_UpperClamp()
{
    /// UV just past the last Robertson entry should clamp to 500 mired (2000K).
    std::vector<double> XYZ =
        rta::core::math::uv_to_XYZ( std::vector<double>{ 0.34, 0.361 } );
    double mired = rta::core::XYZ_to_mired( XYZ );

    OIIO_CHECK_EQUAL_THRESH( mired, 500.0, 1e-5 );
}

void testIDT_XYZtoCameraWeightedMatrix()
{
    rta::core::Metadata metadata;
    init_metadata( metadata );
    rta::core::MetadataSolver *di = new rta::core::MetadataSolver( metadata );
    double mirs[3]      = { 158.8461538462, 350.1400560224, 153.8461538462 };
    double matrix[3][3] = { { 1.0165710542, -0.2791973987, -0.0801820653 },
                            { -0.4881171650, 1.3469051835, 0.1100471308 },
                            { -0.0607157824, 0.3270949763, 0.5439419519 } };

    const std::vector<double> &matrix1 =
        metadata.calibration[0].XYZ_to_RGB_matrix;
    const std::vector<double> &matrix2 =
        metadata.calibration[1].XYZ_to_RGB_matrix;

    std::vector<std::vector<double>> result =
        rta::core::XYZ_to_camera_weighted_matrix(
            mirs[0], mirs[1], mirs[2], matrix1, matrix2 );
    delete di;

    OIIO_CHECK_EQUAL( result.size(), 3 );
    for ( size_t row = 0; row < 3; row++ )
    {
        OIIO_CHECK_EQUAL( result[row].size(), 3 );
        for ( size_t col = 0; col < 3; col++ )
        {
            OIIO_CHECK_EQUAL_THRESH( result[row][col], matrix[row][col], 1e-5 );
        }
    }
}

void check_DNG_matrix(
    const rta::core::Metadata              &metadata,
    std::vector<double>                    &neutralRGB,
    bool                                    expected_result,
    const std::vector<std::vector<double>> &expected_matrix,
    const std::string                      &expected_output,
    const std::string                      &expected_error )
{
    std::vector<std::vector<double>> camera_to_XYZ_matrix;
    bool                             result;
    std::string                      error_message;
    std::string                      stderr_output = capture_stderr( [&]() {
        result = rta::core::find_camera_to_XYZ_matrix(
            metadata, neutralRGB, camera_to_XYZ_matrix, error_message, 2 );
    } );

    OIIO_CHECK_EQUAL( result, expected_result );
    OIIO_CHECK_EQUAL( stderr_output, expected_output );
    OIIO_CHECK_EQUAL( error_message, expected_error );

    if ( result )
    {
        OIIO_CHECK_EQUAL( camera_to_XYZ_matrix.size(), 3 );
        for ( size_t row = 0; row < 3; row++ )
        {
            OIIO_CHECK_EQUAL( camera_to_XYZ_matrix[row].size(), 3 );
            for ( size_t col = 0; col < 3; col++ )
            {
                OIIO_CHECK_EQUAL_THRESH(
                    camera_to_XYZ_matrix[row][col],
                    expected_matrix[row][col],
                    1e-5 );
            }
        }
    }
    else
    {
        OIIO_CHECK_EQUAL( camera_to_XYZ_matrix.size(), 0 );
    }
}

void testIDT_FindCameraToXYZMtx()
{
    rta::core::Metadata metadata;
    init_metadata( metadata );
    std::vector<double> neutralRGB = { 0.6289999865,
                                       1.0000000000,
                                       0.7904000305 };

    std::vector<std::vector<double>> expected_matrix = {
        { 1.0486871734407748, -0.3028543205865859, -0.070207760408238035 },
        { -0.48041023036994102, 1.3572842365125108, 0.10300557220558426 },
        { -0.046805366836249467, 0.31513619294079737, 0.56379096290258068 }
    };

    rta::core::math::inverse( expected_matrix, expected_matrix );

    check_DNG_matrix(
        metadata,
        neutralRGB,
        true,
        expected_matrix,
        "Found illuminant: 5566k.\n",
        "" );
}

void testIDT_FindCameraToXYZMtx_NoIlluminant()
{
    rta::core::Metadata metadata;
    init_metadata( metadata );
    metadata.calibration[0].illuminant = 0;

    std::vector<double> neutralRGB = { 0.5, 0.5, 0.5 };

    // The expected result is the inverse of the first camera matrix
    auto m1 = metadata.calibration[0].XYZ_to_RGB_matrix;
    auto m2 = rta::core::stack_rows( m1, 3 );

    std::vector<std::vector<double>> m3;
    rta::core::math::inverse( m2, m3 );

    check_DNG_matrix(
        metadata,
        neutralRGB,
        true,
        m3,
        "No calibration illuminants were found.\n",
        "" );
}

void testIDT_FindCameraToXYZMtx_EmptyNeutral()
{
    rta::core::Metadata metadata;
    init_metadata( metadata );

    std::vector<double> neutralRGB = {};

    // The expected result is the inverse of the first camera matrix
    auto m1 = metadata.calibration[0].XYZ_to_RGB_matrix;
    auto m2 = rta::core::stack_rows( m1, 3 );

    std::vector<std::vector<double>> m3;
    rta::core::math::inverse( m2, m3 );

    check_DNG_matrix(
        metadata,
        neutralRGB,
        true,
        m3,
        "No neutral RGB values were found.\n",
        "" );
}

void testIDT_FindCameraToXYZMtx_ExactMatchMired()
{
    rta::core::Metadata metadata;
    init_metadata( metadata );
    metadata.calibration[0].XYZ_to_RGB_matrix = k_identity_xyz_to_rgb;
    metadata.calibration[1].XYZ_to_RGB_matrix = k_identity_xyz_to_rgb;
    metadata.calibration[1].illuminant        = 32768 + 10000;

    std::vector<double> neutral_RGB = { 0.97347064038736957,
                                        1.0,
                                        1.4953965764168315 };

    check_DNG_matrix(
        metadata,
        neutral_RGB,
        true,
        rta::core::stack_rows( k_identity_xyz_to_rgb, 3 ),
        "Found illuminant: 10000k.\n",
        "" );
}

void testIDT_FindCameraToXYZMtx_NonInvertibleFirstSample()
{
    // The first sample uses the first calibration matrix as is, which is
    // singular here. The sample has to be skipped without seeding the
    // bracket interpolation, so the search continues from the next sample.
    rta::core::Metadata metadata;
    init_metadata( metadata );
    metadata.calibration[0].illuminant        = 21;
    metadata.calibration[1].illuminant        = 17;
    metadata.calibration[0].XYZ_to_RGB_matrix = { 1, 0, 0, 1, 0, 0, 1, 0, 0 };

    std::vector<double> neutralRGB = { 0.6289999865,
                                       1.0000000000,
                                       0.7904000305 };

    std::vector<std::vector<double>> expected_matrix = {
        { 1.0002254267287176, -0.0069668493523752095, -0.0021034784893107592 },
        { 0.96204747111145017, 0.034244821864608622, 0.0028462422751585441 },
        { 0.97289625427054915, 0.0084049987930366991, 0.013733743656872396 }
    };

    rta::core::math::inverse( expected_matrix, expected_matrix );

    check_DNG_matrix(
        metadata,
        neutralRGB,
        true,
        expected_matrix,
        "Found illuminant: 6295k.\n",
        "" );
}

void testIDT_FindCameraToXYZMtx_MatchAtHighMired()
{
    // A neutral shot under the first calibration illuminant (2856K, the
    // warm end of the sweep) is only found if high_mired itself is sampled.
    // Only the matrix is checked: the logged temperature rounds down from
    // 2856.00002K, too close to the integer boundary to pin.
    rta::core::Metadata metadata;
    init_metadata( metadata );

    std::vector<std::vector<double>> expected_matrix =
        rta::core::stack_rows( metadata.calibration[0].XYZ_to_RGB_matrix, 3 );
    std::vector<double> neutralRGB = rta::core::math::product(
        expected_matrix, rta::core::color_temperature_to_XYZ( 2856.0 ) );
    rta::core::math::inverse( expected_matrix, expected_matrix );

    std::vector<std::vector<double>> camera_to_XYZ_matrix;
    std::string                      error_message;
    OIIO_CHECK_ASSERT( rta::core::find_camera_to_XYZ_matrix(
        metadata, neutralRGB, camera_to_XYZ_matrix, error_message, 0 ) );
    OIIO_CHECK_EQUAL( camera_to_XYZ_matrix.size(), 3 );
    for ( size_t row = 0; row < 3; row++ )
        for ( size_t col = 0; col < 3; col++ )
            OIIO_CHECK_EQUAL_THRESH(
                camera_to_XYZ_matrix[row][col],
                expected_matrix[row][col],
                1e-5 );
}

void testIDT_FindCameraToXYZMtx_KnownIlluminants()
{
    // For a neutral shot under a known colour temperature between the two
    // calibration illuminants, the solver has to land on that temperature.
    // The neutral is built from the interpolated matrix at that temperature,
    // so the solver must return (the inverse of) the same matrix.
    rta::core::Metadata metadata;
    init_metadata( metadata );

    const std::vector<double> &matrix1 =
        metadata.calibration[0].XYZ_to_RGB_matrix;
    const std::vector<double> &matrix2 =
        metadata.calibration[1].XYZ_to_RGB_matrix;
    double mired1 = rta::core::kelvin_to_mired( 2856.0 );
    double mired2 = rta::core::kelvin_to_mired( 6500.0 );

    for ( double kelvin: { 3000.0, 3700.5, 4500.0, 5500.0, 6200.0 } )
    {
        double mired = rta::core::kelvin_to_mired( kelvin );

        std::vector<std::vector<double>> expected_matrix =
            rta::core::XYZ_to_camera_weighted_matrix(
                mired, mired1, mired2, matrix1, matrix2 );
        std::vector<double> neutralRGB = rta::core::math::product(
            expected_matrix, rta::core::color_temperature_to_XYZ( kelvin ) );
        rta::core::math::inverse( expected_matrix, expected_matrix );

        std::vector<std::vector<double>> camera_to_XYZ_matrix;
        std::string                      error_message;
        OIIO_CHECK_ASSERT( rta::core::find_camera_to_XYZ_matrix(
            metadata, neutralRGB, camera_to_XYZ_matrix, error_message, 0 ) );
        OIIO_CHECK_EQUAL( camera_to_XYZ_matrix.size(), 3 );
        for ( size_t row = 0; row < 3; row++ )
            for ( size_t col = 0; col < 3; col++ )
                OIIO_CHECK_EQUAL_THRESH(
                    camera_to_XYZ_matrix[row][col],
                    expected_matrix[row][col],
                    1e-5 );
    }
}

void testIDT_FindCameraToXYZMtx_SingleCalibration()
{
    // A DNG with only ColorMatrix1 leaves the second calibration with
    // illuminant 0 and an all-zero matrix (image_converter) or an empty one
    // (metadata built by hand); a zero matrix next to a known illuminant is
    // the same case. The first matrix is used as is in all of them.
    rta::core::Metadata metadata;
    init_metadata( metadata );

    std::vector<double> neutralRGB = { 0.6289999865,
                                       1.0000000000,
                                       0.7904000305 };

    std::vector<std::vector<double>> expected_matrix =
        rta::core::stack_rows( metadata.calibration[0].XYZ_to_RGB_matrix, 3 );
    rta::core::math::inverse( expected_matrix, expected_matrix );

    metadata.calibration[1].illuminant = 0;
    metadata.calibration[1].XYZ_to_RGB_matrix.assign( 9, 0.0 );
    check_DNG_matrix(
        metadata,
        neutralRGB,
        true,
        expected_matrix,
        "Only one calibration was found.\n",
        "" );

    metadata.calibration[1].XYZ_to_RGB_matrix.clear();
    check_DNG_matrix(
        metadata,
        neutralRGB,
        true,
        expected_matrix,
        "Only one calibration was found.\n",
        "" );

    metadata.calibration[1].illuminant = 21;
    metadata.calibration[1].XYZ_to_RGB_matrix.assign( 9, 0.0 );
    check_DNG_matrix(
        metadata,
        neutralRGB,
        true,
        expected_matrix,
        "Only one calibration was found.\n",
        "" );
}

void testIDT_FindCameraToXYZMtx_IdenticalIlluminants()
{
    // Two calibrations for the same illuminant leave an empty range to
    // sweep; the first matrix is used as is, silently, as before.
    rta::core::Metadata metadata;
    init_metadata( metadata );
    metadata.calibration[1].illuminant = metadata.calibration[0].illuminant;

    std::vector<double> neutralRGB = { 0.6289999865,
                                       1.0000000000,
                                       0.7904000305 };

    std::vector<std::vector<double>> expected_matrix =
        rta::core::stack_rows( metadata.calibration[0].XYZ_to_RGB_matrix, 3 );
    rta::core::math::inverse( expected_matrix, expected_matrix );

    check_DNG_matrix( metadata, neutralRGB, true, expected_matrix, "", "" );
}

void testIDT_FindCameraToXYZMtx_Fail()
{
    std::vector<double> non_invertible_mat = { 1, 0, 0, 1, 0, 0, 1, 0, 0 };

    std::vector<std::vector<double>> empty_mat;

    rta::core::Metadata metadata;
    init_metadata( metadata );
    metadata.calibration[0].XYZ_to_RGB_matrix = non_invertible_mat;
    metadata.calibration[1].XYZ_to_RGB_matrix = non_invertible_mat;
    metadata.calibration[1].illuminant        = 32768 + 10000;

    std::vector<double> neutral_RGB = { 0.97347064038736957,
                                        1.0,
                                        1.4953965764168315 };

    check_DNG_matrix(
        metadata,
        neutral_RGB,
        false,
        empty_mat,
        "",
        "Failed to find a suitable illuminant." );
}
void testIDT_ColorTemperatureToXYZ()
{
    double              cct    = 6500.0;
    double              XYZ[3] = { 0.3135279229, 0.3235340821, 0.3629379950 };
    std::vector<double> result = rta::core::color_temperature_to_XYZ( cct );

    for ( int i = 0; i < countSize( XYZ ); i++ )
        OIIO_CHECK_EQUAL_THRESH( result[i], XYZ[i], 1e-5 );
}

void testIDT_ColorTemperatureToXYZ_ClampHighMired()
{
    /// Mired below the Robertson table should clamp to the last entry.
    const double        cct    = 200.0;
    std::vector<double> result = rta::core::color_temperature_to_XYZ( cct );
    std::vector<double> expected =
        rta::core::math::uv_to_XYZ( std::vector<double>{ 0.33724, 0.36051 } );

    for ( int i = 0; i < countSize( expected ); i++ )
        OIIO_CHECK_EQUAL_THRESH( result[i], expected[i], 1e-5 );
}

void testIDT_GetCameraXYZWhitePoint_UsesIlluminantWhenNeutralEmpty()
{
    rta::core::Metadata metadata;
    init_metadata( metadata );
    metadata.neutral_RGB.clear();

    std::vector<std::vector<double>> camera_to_XYZ;
    std::vector<double>              camera_XYZ_white_point;
    std::string                      error_message;
    bool                             success;

    std::string stderr_output = capture_stderr( [&]() {
        success = rta::core::get_camera_XYZ_matrix_and_white_point(
            metadata, camera_to_XYZ, camera_XYZ_white_point, error_message, 2 );
    } );

    OIIO_CHECK_ASSERT( success );

    // Expect illuminant 17 fallback (normalized Y=1.0) when neutral_RGB is empty.
    std::vector<double> expected = { 1.098445424569, 1.0, 0.355920076967 };
    OIIO_CHECK_EQUAL( stderr_output, "No neutral RGB values were found.\n" );
    for ( int i = 0; i < countSize( expected ); i++ )
        OIIO_CHECK_EQUAL_THRESH( camera_XYZ_white_point[i], expected[i], 1e-5 );
}

void testIDT_MatrixRGBtoXYZ_failure()
{
    double chromaticities[4][2] = {
        { 1.0, 1.0 }, { 1.0, 1.0 }, { 1.0, 1.0 }, { 1.0, 1.0 }
    };

    std::vector<std::vector<double>> result;

    bool success = rta::core::matrix_RGB_to_XYZ( chromaticities, result );
    OIIO_CHECK_ASSERT( !success );
}

void testIDT_MatrixRGBtoXYZ_success()
{
    double XYZ[3][3] = { { 0.952552395938, 0.000000000000, 0.000093678632 },
                         { 0.343966449765, 0.728166096613, -0.072132546379 },
                         { 0.000000000000, 0.000000000000, 1.008825184352 } };

    std::vector<std::vector<double>> result;

    bool success =
        rta::core::matrix_RGB_to_XYZ( rta::core::chromaticitiesACES, result );
    OIIO_CHECK_ASSERT( success );
    OIIO_CHECK_EQUAL( result.size(), 3 );
    for ( size_t row = 0; row < 3; row++ )
    {
        OIIO_CHECK_EQUAL( result[row].size(), 3 );
        for ( size_t col = 0; col < 3; col++ )
            OIIO_CHECK_EQUAL_THRESH( result[row][col], XYZ[row][col], 1e-5 );
    }
}

void testIDT_GetDNGCATMatrix()
{
    rta::core::Metadata metadata;
    init_metadata( metadata );
    rta::core::MetadataSolver *di = new rta::core::MetadataSolver( metadata );
    double                     matrix[3][3] = {
        { 0.99099652028664909, -0.0039432226891074323, 0.018921317065371118 },
        { -0.0039159159820485179, 0.99816564406286434, 0.0060505224917670325 },
        { 0.0040217656639693206, -0.0069148526777877001, 1.1040273790037682 }
    };

    DISABLE_DEPRECATED_WARNINGS
    std::vector<std::vector<double>> result = di->calculate_CAT_matrix();
    ENABLE_WARNINGS
    delete di;

    for ( size_t i = 0; i < 3; i++ )
        for ( size_t j = 0; j < 3; j++ )
            OIIO_CHECK_EQUAL_THRESH( result[i][j], matrix[i][j], 1e-5 );
}

void testIDT_GetDNGIDTMatrix()
{
    rta::core::Metadata metadata;
    init_metadata( metadata );
    rta::core::MetadataSolver *di = new rta::core::MetadataSolver( metadata );
    double                     matrix[3][3] = {
        { 0.68832510354036558, 0.21027184302848373, 0.10504235016823139 },
        { -0.0074165224762133899, 1.0071009763365999, 0.0039548428394460544 },
        { -0.086152187513382994, -0.50370399487211537, 1.5934954790790503 }
    };

    DISABLE_DEPRECATED_WARNINGS
    std::vector<std::vector<double>> result = di->calculate_IDT_matrix();
    ENABLE_WARNINGS
    delete di;

    for ( size_t i = 0; i < 3; i++ )
        for ( size_t j = 0; j < 3; j++ )
            OIIO_CHECK_EQUAL_THRESH( result[i][j], matrix[i][j], 1e-5 );
}

void testIDT_GetDNGTransformMatrix()
{
    rta::core::Metadata metadata;
    init_metadata( metadata );
    rta::core::MetadataSolver solver( metadata );
    double                    matrix[3][3] = {
        { 0.68832510354036558, 0.21027184302848373, 0.10504235016823139 },
        { -0.0074165224762133899, 1.0071009763365999, 0.0039548428394460544 },
        { -0.086152187513382994, -0.50370399487211537, 1.5934954790790503 }
    };

    bool                              result = solver.calculate_transform();
    std::vector<std::vector<double>> &transform_matrix =
        solver.transform_matrix;

    OIIO_CHECK_ASSERT( result );
    for ( size_t i = 0; i < 3; i++ )
        for ( size_t j = 0; j < 3; j++ )
            OIIO_CHECK_EQUAL_THRESH(
                transform_matrix[i][j], matrix[i][j], 1e-5 );
}

/// Without neutral RGB values the solver must not crash, and must keep
/// white-balanced greys neutral.
void testIDT_GetDNGTransformMatrix_EmptyNeutral()
{
    rta::core::Metadata metadata;
    init_metadata( metadata );
    metadata.neutral_RGB.clear();
    rta::core::MetadataSolver solver( metadata );

    OIIO_CHECK_ASSERT( solver.calculate_transform() );
    OIIO_CHECK_EQUAL( solver.transform_matrix.size(), 3 );

    std::vector<double> grey =
        rta::core::math::product( solver.transform_matrix, { 1.0, 1.0, 1.0 } );
    OIIO_CHECK_ASSERT( grey[1] > 0.0 );
    OIIO_CHECK_EQUAL_THRESH( grey[0] / grey[1], 1.0, 1e-4 );
    OIIO_CHECK_EQUAL_THRESH( grey[2] / grey[1], 1.0, 1e-4 );
}

/// If the camera response to the white point can not be calculated, the solver
/// must report it, and not return a matrix.
void testIDT_GetDNGTransformMatrix_EmptyNeutral_Fail()
{
    rta::core::Metadata metadata;
    init_metadata( metadata );
    metadata.neutral_RGB.clear();
    // Large values can be inverted, but the result is too small to be inverted
    // back.
    for ( auto &calibration: metadata.calibration )
        for ( auto &value: calibration.XYZ_to_RGB_matrix )
            value *= 1e5;
    rta::core::MetadataSolver solver( metadata );

    OIIO_CHECK_ASSERT( !solver.calculate_transform() );
    OIIO_CHECK_EQUAL(
        solver.last_error_message, "Camera-to-XYZ matrix is not invertible." );
    OIIO_CHECK_EQUAL( solver.transform_matrix.size(), 0 );
}

void testIDT_calculate_transform_Fail()
{
    std::vector<double> non_invertible_mat = { 1, 0, 0, 1, 0, 0, 1, 0, 0 };

    std::vector<std::vector<double>> empty_mat;

    std::vector<double> neutral_RGB = { 0.97347064038736957,
                                        1.0,
                                        1.4953965764168315 };

    rta::core::Metadata metadata;
    init_metadata( metadata );
    metadata.calibration[0].XYZ_to_RGB_matrix = non_invertible_mat;
    metadata.calibration[1].XYZ_to_RGB_matrix = non_invertible_mat;
    metadata.calibration[1].illuminant        = 32768 + 10000;
    metadata.neutral_RGB                      = neutral_RGB;

    rta::core::MetadataSolver solver( metadata );

    bool success = solver.calculate_transform();

    OIIO_CHECK_ASSERT( !success );
    OIIO_CHECK_EQUAL(
        solver.last_error_message, "Failed to find a suitable illuminant." );
    OIIO_CHECK_EQUAL( solver.transform_matrix.size(), 0 );
}

int main( int, char ** )
{
    testIDT_CcttoMired();
    testIDT_RobertsonLength();
    testIDT_LightSourceToColorTemp();
    testIDT_LightSourceToColorTemp_AllStandardTags();
    testIDT_LightSourceToColorTemp_Extended();
    testIDT_LightSourceToColorTemp_Default();
    testIDT_XYZToMired();
    testIDT_XYZToMired_LowerClamp();
    testIDT_XYZToMired_UpperClamp();
    testIDT_XYZtoCameraWeightedMatrix();
    testIDT_FindCameraToXYZMtx();
    testIDT_FindCameraToXYZMtx_NoIlluminant();
    testIDT_FindCameraToXYZMtx_EmptyNeutral();
    testIDT_FindCameraToXYZMtx_ExactMatchMired();
    testIDT_FindCameraToXYZMtx_NonInvertibleFirstSample();
    testIDT_FindCameraToXYZMtx_MatchAtHighMired();
    testIDT_FindCameraToXYZMtx_KnownIlluminants();
    testIDT_FindCameraToXYZMtx_SingleCalibration();
    testIDT_FindCameraToXYZMtx_IdenticalIlluminants();
    testIDT_FindCameraToXYZMtx_Fail();
    testIDT_ColorTemperatureToXYZ();
    testIDT_ColorTemperatureToXYZ_ClampHighMired();
    testIDT_GetCameraXYZWhitePoint_UsesIlluminantWhenNeutralEmpty();
    testIDT_MatrixRGBtoXYZ_success();
    testIDT_MatrixRGBtoXYZ_failure();
    testIDT_GetDNGCATMatrix();
    testIDT_GetDNGIDTMatrix();
    testIDT_GetDNGTransformMatrix();
    testIDT_GetDNGTransformMatrix_EmptyNeutral();
    testIDT_GetDNGTransformMatrix_EmptyNeutral_Fail();
    testIDT_calculate_transform_Fail();

    return unit_test_failures;
}
