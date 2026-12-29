// SPDX-License-Identifier: Apache-2.0
// Copyright Contributors to the rawtoaces Project.

#pragma once

#include <OpenImageIO/imagebuf.h>
#include <OpenImageIO/argparse.h>

namespace rta
{
namespace util
{

/// Collect all files from given `paths` into batches.
/// For each path that is a directory, a batch is created in the returned vector
/// and filled with the file names. Invalid paths are skipped with an error
/// message.
///
/// First batch is reserved for all paths that are individual files. If no such
/// paths are provided, the first batch will be empty.
///
/// @param paths vector of paths to files or directories to process.
/// @return vector of batches, where each batch contains files from one input path.
std::vector<std::vector<std::string>>
collect_image_files( const std::vector<std::string> &paths );

/// The ImageConverter class is the main interface for converting RAW images to
/// ACES format. It provides a high-level API that handles the entire conversion
/// pipeline.
class ImageConverter
{
public:
    /// Status codes for operation results.
    enum class Status
    {
        /// Operation completed successfully.
        Success,
        /// Output file already exists and overwrite is not enabled.
        FileExists,
        /// Input file does not exist.
        InputFileNotFound,
        /// Empty input filename provided.
        EmptyInputFilename,
        /// Filesystem error occurred.
        FilesystemError,
        /// Output directory does not exist and cannot be created.
        OutputDirectoryError,
        /// Invalid path format.
        InvalidPath,
        /// Failed to configure the image reader.
        ConfigurationError,
        /// Failed to read the image file.
        ReadError,
        /// Failed to apply lens correction.
        LensCorrectionError,
        /// Failed to apply colour space conversion.
        MatrixApplicationError,
        /// Failed to apply scale.
        ScaleApplicationError,
        /// Failed to apply crop.
        CropApplicationError,
        /// Failed to save the output file.
        WriteError,
        /// Failed to locate spectral measurements database.
        DatabaseNotFound,
        /// Unknown error.
        UnknownError
    };

    /// The structure containing all parameters needed to configure image conversion.
    struct Settings
    {
        /// The enumerator containing all supported white-balancing methods.
        enum class WBMethod
        {
            /// Use the metadata provided in the image file. This mode is mostly
            /// usable with DNG files, as the information needed for conversion
            /// is mandatory in the DNG format.
            Metadata,
            /// White balance to a specified illuminant. See the `illuminant`
            /// property for more information on the supported illuminants. This
            /// mode can only be used if spectral sensitivities are available for
            /// the camera.
            Illuminant,
            /// Calculate white balance by averaging over a specified region of
            /// the image. See `WB_box`. In this mode if an empty box is provided,
            /// white balancing is done by averaging over the whole image.
            Box,
            /// Use custom white balancing multipliers. This mode is useful if
            /// the white balancing coefficients are calculated by an external
            /// tool.
            Custom
        };

        /// The selected white-balancing method to use for conversion.
        WBMethod WB_method = WBMethod::Metadata;

        /// The enumerator containing all supported colour transform matrix calculation methods.
        enum class MatrixMethod
        {
            /// Automatically choose the best available matrix method.
            ///
            /// - If spectral sensitivity data for the camera is available,
            ///   use `Spectral`.
            /// - Otherwise, fall back to `Metadata`.
            Auto,
            /// Use the camera spectral sensitivity curves to solve for the colour
            /// conversion matrix. In this mode the illuminant is either provided
            /// directly in `illuminant` if `WB_method` ==
            /// `WBMethod::Illuminant`, or the best illuminant is derived from the
            /// white balancing multipliers.
            Spectral,
            /// Use the metadata provided in the image file. This mode is mostly
            /// usable with DNG files, as the information needed for conversion
            /// is mandatory in the DNG format.
            Metadata,
            /// Use the Adobe colour matrix for the camera supplied in LibRaw.
            Adobe,
            /// Specify a full camera RGB to ACES AP0 matrix in `custom_matrix`.
            /// The matrix is applied directly, without an additional XYZ to
            /// ACES conversion. It can be calculated by an external tool.
            Custom
        };

        /// The selected colour transform matrix calculation method to use for conversion.
        MatrixMethod matrix_method = MatrixMethod::Auto;

        /// The enumerator containing all supported cropping modes.
        enum class CropMode
        {
            /// Write out full sensor area.
            Off,
            /// Write out full sensor area, mark the crop area as the display window.
            Soft,
            /// Write out only the crop area.
            Hard
        };

        /// The selected cropping mode to use for conversion.
        CropMode crop_mode = CropMode::Hard;

        /// An illuminant to use for white balancing and/or colour matrix
        /// calculation. Only used when `WB_method` ==
        /// `WBMethod::Illuminant` and `matrix_method` == `MatrixMethod::Spectral`.
        ///
        /// An illuminant can be provided as a black body correlated colour
        /// temperature, like `3200K`; or a D-series illuminant, like `D56`;
        /// or any other illuminant, in such case it must be present in the data
        /// folder.
        std::string illuminant;

        /// Linear highlight headroom factor. Pixel scaling uses `headroom * scale`.
        float headroom = 6.0;

        /// Box to use for white balancing when `WB_method` == `WBMethod::Box`.
        /// (default = (0,0,0,0) - full image)
        int WB_box[4] = { 0, 0, 0, 0 };

        /// Custom white balance multipliers to be used when
        /// `WB_method` == `WBMethod::Custom`.
        float custom_WB[4] = { 1.0, 1.0, 1.0, 1.0 };

        /// Custom camera RGB to ACES AP0 matrix to be used when
        /// `matrix_method` == `MatrixMethod::Custom`.
        /// Applied directly; it must include the complete colour-space transform
        /// to ACES AP0. No additional XYZ to ACES conversion is composed.
        float custom_matrix[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };

        /// Camera manufacturer name to be used for spectral sensitivity
        /// curves lookup.
        std::string custom_camera_make;

        /// Camera model name to be used for spectral sensitivity
        /// curves lookup.
        std::string custom_camera_model;

        //----------------------------------------------------------------------
        // Libraw-specific options:

        /// Enable automatic exposure adjustment.
        bool auto_bright = false;

        /// Automatically lower the linearity threshold provided in the
        /// metadata by this scaling factor.
        float adjust_maximum_threshold = 0.75;

        /// If >= 0, override the black level specified in the file metadata.
        int black_level = -1;

        /// If >= 0, override the saturation level specified in the file
        ///  metadata.
        int saturation_level = -1;

        /// Decode the image at half size resolution.
        bool half_size = false;

        /// Highlight recovery mode, as supported by OpenImageIO/Libraw
        /// 0 = clip, 1 = unclip, 2 = blend, 3..9 = rebuild.
        int highlight_mode = 0;

        /// If not -1, override the orientation specified in the metadata.
        /// 1..8 correspond to EXIF orientation codes
        /// (0 = none, 3 = 180 deg, 6 = 90 deg CCW, 8 = 90 deg CW.)
        int flip = -1;

        /// Apply custom crop. If not specified (all values are zeroes),
        /// the default crop is applied, which should match the crop of the
        /// in-camera JPEG.
        int crop_box[4] = { 0, 0, 0, 0 };

        /// Red and blue scale factors for chromatic aberration correction.
        float chromatic_aberration[2] = { 1.0f, 1.0f };

        /// Wavelet denoising threshold.
        float denoise_threshold = 0;

        /// Additional scaling factor to apply to the pixel values.
        float scale = 1.0f;

        /// Demosaicing algorithm. Supported options: 'linear', 'VNG', 'PPG',
        /// 'AHD', 'DCB', 'DHT', 'AAHD.
        std::string demosaic_algorithm = "AHD";

        /// A path to the file containing a list of bad bixels in libraw format:
        /// a plain text where each line describes a single bad pixel using
        /// three numbers separated by whitespace for the column, row and UNIX
        /// timestamp.
        std::string bad_pixels_path;

        //----------------------------------------------------------------------
        // Global config:

        /// Directory containing rawtoaces spectral sensitivity and illuminant
        /// data files. Overrides the default search path and the
        /// RAWTOACES_DATA_PATH environment variable.
        std::vector<std::string> database_directories;

        /// Allows overwriting existing files.
        bool overwrite = false;

        /// Create output directories if they don't exist.
        bool create_dirs = false;

        /// The directory to write the output files to.
        std::string output_dir;

        /// Output file compression type.
        /// Supported options include none, rle, zip, zips, piz, pxr24, b44, b44a,
        /// dwaa, dwab, htj2k256, htj2k32.
        /// An empty string (the default) writes uncompressed output, as does `none`.
        std::string compression;

        //----------------------------------------------------------------------
        // Lens correction:

        /// The enumerator containing all supported lens correction types.
        enum class LensCorrectionType
        {
            None       = 0,
            Aberration = 1 << 0,
            Distortion = 1 << 1,
            Vignetting = 1 << 2
        };

        /// @{
        /// Bit-wise operators on lens correction types
        friend LensCorrectionType operator&(
            const LensCorrectionType &lhs, const LensCorrectionType &rhs );

        friend LensCorrectionType operator|(
            const LensCorrectionType &lhs, const LensCorrectionType &rhs );

        friend LensCorrectionType &
        operator|=( LensCorrectionType &lhs, const LensCorrectionType &rhs );
        /// @}

        /// Convenience operator to simplify testing for enabled flags.
        /// Performs `bit-wise and` and returns true if not zero.
        friend bool operator&&(
            const LensCorrectionType &lhs, const LensCorrectionType &rhs );

        /// The requested lens correction types.
        /// No correction is requested by default. Combine LensCorrectionType
        /// values to enable it.
        LensCorrectionType lens_correction_types = LensCorrectionType::None;

        /// If true, treat lens correction as mandatory. The conversion will
        /// fail if any of the correction types above is requested,
        /// but rawtoaces is unable to obtain a suitable lens model.
        bool require_lens_correction = false;

        /// Lens manufacturer name to be used for lens correction data lookup.
        std::string custom_lens_make;

        /// Lens model name to be used for lens correction data lookup.
        std::string custom_lens_model;

        /// Aperture (f-number) to be used for lens correction.
        float custom_aperture = 0.0f;

        /// Focal length to be used for lens correction.
        float custom_focal_length = 0.0f;

        /// Focus distance to be used for lens correction.
        float custom_focus_distance = 0.0f;

        //----------------------------------------------------------------------
        // Diagnostic:

        /// Log the execution time of each step of image processing.
        bool use_timing = false;

        /// Disable caching.
        bool disable_cache = false;

        /// Disable calling exiftool to fetch missing metadata.
        bool disable_exiftool = false;

        /// Keep the diagnostic attributes in the output exr file.
        /// The attributes contain the information about the transforms being
        /// applied to the image and start with the prefix ``"rta"``.
        bool keep_diagnostic_attributes = false;

        /// Verbosity level.
        int verbosity = 0;
    };

    /// The conversion settings.
    Settings settings;

    /// This property holds the error code from the most recent method call that returns a bool.
    Status status = Status::Success;

    /// Error message from the most recent method call that returned false.
    std::string last_error_message;

    /// Initialise the parser object with all the command line parameters
    /// used by this tool. The method also sets the help and usage strings.
    /// The parser object can be amended by the calling code afterwards if
    /// needed. This method is optional, all of the settings above can be
    /// modified directly.
    /// @param arg_parser The command line parser object to be updated.
    void init_parser( OIIO::ArgParse &arg_parser );

    /// Initialise the converter settings from the command line parser object.
    /// Prior to calling this, first initialise the object via
    /// `ImageConverter::init_parser()`, and call
    /// `OIIO::ArgParse::parse_args()`.
    /// This method is optional, all of the settings above can be modified
    /// directly.
    /// @param arg_parser the command line parser object
    /// @return `true` if parsed successfully
    bool parse_parameters( const OIIO::ArgParse &arg_parser );

    /// Collects all camera raw formats supported by this version.
    std::vector<std::string> get_supported_formats() const;

    /// Collects all illuminants supported by this version.
    std::vector<std::string> get_supported_illuminants() const;

    /// Collects all camera models for which spectral sensitivity data is
    /// available in the database.
    std::vector<std::string> get_supported_cameras() const;

    /// Configures the converter using the requested white balance and colour
    /// matrix method, and the metadata of the file provided in `input_file`.
    /// This method loads the metadata from the given image file and
    /// initialises the options to give the OIIO raw image reader to
    /// decode the pixels.
    /// @param input_filename
    ///    A file name of the raw image file to read the metadata from.
    /// @param options
    ///    Conversion hints to be passed to OIIO when reading an image file.
    ///    The list can be pre- or post- updated with other hints, unrelated to
    ///    the rawtoaces conversion.
    /// @return
    ///    `true` if configured successfully.
    bool configure(
        const std::string &input_filename, OIIO::ParamValueList &options );

    /// Configures the converter using the requested white balance and colour
    /// matrix method, and the metadata of the given OIIO::ImageSpec object.
    /// Use this method if you already have an image read from file to save
    /// on disk operations.
    /// @param imageSpec
    ///    An image spec obtained from OIIO::ImageInput or OIIO::ImageBuf.
    /// @param options
    ///    Conversion hints to be passed to OIIO when reading an image file.
    ///    The list can be pre- or post- updated with other hints, unrelated to
    ///    the rawtoaces conversion.
    /// @return
    ///    `true` if configured successfully.
    bool configure(
        const OIIO::ImageSpec &imageSpec, OIIO::ParamValueList &options );

    /// Load an image from a given `path` into a `buffer` using the `hints`
    /// calculated by the `configure` method. The hints can be manually
    /// modified prior to invoking this method.
    /// @param path
    ///     Path to where the image from.
    /// @param hints
    ///     Conversion hints to be passed to OIIO when reading an image file.
    /// @param buffer
    ///     Destination buffer where the image loaded into.
    /// @param data_type
    ///     Data type of the samples in the destination buffer.
    /// @return
    ///     `true` if image loaded successfully.
    bool load_image(
        const std::string          &path,
        const OIIO::ParamValueList &hints,
        OIIO::ImageBuf             &buffer,
        OIIO::TypeDesc              data_type = OIIO::TypeDesc::FLOAT );

    /// Apply the requested lens corrections atomically. On failure neither
    /// buffer is modified. This method reports failure even when correction is
    /// optional; process_buffer and process_image handle the optional fallback.
    /// @param dst
    ///     Destination image buffer.
    /// @param src
    ///     Source image buffer, can be the same as `dst` for in-place
    ///     conversion.
    /// @return
    ///    `true` if applied successfully.
    bool
    apply_lens_correction( OIIO::ImageBuf &dst, const OIIO::ImageBuf &src );

    /// Apply the colour space conversion matrix (or matrices) to convert the
    /// image buffer from the raw camera colour space to ACES.
    /// @param dst
    ///     Destination image buffer.
    /// @param src
    ///     Source image buffer, can be the same as `dst` for in-place
    ///     conversion.
    /// @param roi
    ///     Ignored. This overload processes the whole image and will be
    ///     removed in v3.
    /// @return
    ///    `true` if applied successfully.
    [[deprecated(
        "This method will be removed in v3. Use the version of "
        "`apply_matrix()` without the roi parameter." )]] bool
    apply_matrix(
        OIIO::ImageBuf &dst, const OIIO::ImageBuf &src, OIIO::ROI roi );
    /// Apply the colour space conversion matrix (or matrices) to convert the
    /// image buffer from the raw camera colour space to ACES.
    /// @param dst
    ///     Destination image buffer.
    /// @param src
    ///     Source image buffer, can be the same as `dst` for in-place
    ///     conversion.
    /// @return
    ///    `true` if applied successfully.
    bool apply_matrix( OIIO::ImageBuf &dst, const OIIO::ImageBuf &src );

    /// Multiply image buffer pixel values by `settings.headroom * settings.scale`.
    /// @param dst
    ///     Destination image buffer.
    /// @param src
    ///     Source image buffer, can be the same as `dst` for in-place
    ///     conversion.
    /// @param roi
    ///     Ignored. This overload processes the whole image and will be
    ///     removed in v3.
    /// @return
    ///    `true` if applied successfully.
    [[deprecated(
        "This method will be removed in v3. Use the version of "
        "`apply_scale()` without the roi parameter." )]] bool
    apply_scale(
        OIIO::ImageBuf &dst, const OIIO::ImageBuf &src, OIIO::ROI roi );

    /// Apply the headroom scale to image buffer.
    /// @param dst
    ///     Destination image buffer.
    /// @param src
    ///     Source image buffer, can be the same as `dst` for in-place
    ///     conversion.
    /// @return
    ///    `true` if applied successfully.
    bool apply_scale( OIIO::ImageBuf &dst, const OIIO::ImageBuf &src );

    /// Apply the cropping mode as specified in crop_mode.
    /// @param dst
    ///     Destination image buffer.
    /// @param src
    ///     Source image buffer, can be the same as `dst` for in-place
    ///     conversion.
    /// @param roi
    ///     Ignored. This overload processes the whole image and will be
    ///     removed in v3.
    /// @return
    ///    `true` if applied successfully.
    [[deprecated(
        "This method will be removed in v3. Use the version of "
        "`apply_crop()` without the roi parameter." )]] bool
    apply_crop( OIIO::ImageBuf &dst, const OIIO::ImageBuf &src, OIIO::ROI roi );

    /// Apply the cropping mode as specified in crop_mode.
    /// @param dst
    ///     Destination image buffer.
    /// @param src
    ///     Source image buffer, can be the same as `dst` for in-place
    ///     conversion.
    /// @return
    ///    `true` if applied successfully.
    bool apply_crop( OIIO::ImageBuf &dst, const OIIO::ImageBuf &src );

    /// Make output file path and check if it is writable.
    /// @param path
    ///     A reference to a variable containing the input file path. The output file path gets generated
    ///     in-place.
    /// @param suffix
    ///     A suffix to add to the file name.
    /// @return
    ///    `true` if the file can be written, e.g. the output directory exists, or creating directories
    ///     is allowed; the file does not exist or overwriting is allowed.
    bool
    make_output_path( std::string &path, const std::string &suffix = "_aces" );

    /// Saves the image into ACES Container.
    /// @param output_filename
    ///     Full path to the file to be saved.
    /// @param buf
    ///     Image buffer to be saved.
    /// @param data_type
    ///     Data type of the samples to be written out.
    /// @return
    ///    `true` if saved successfully.
    bool save_image(
        const std::string    &output_filename,
        const OIIO::ImageBuf &buf,
        OIIO::TypeDesc        data_type = OIIO::TypeDesc::HALF );

    /// A convenience single-call method to process an image buffer.
    /// Equivalent to calling `apply_lens_correction`, `apply_matrix`,
    /// `apply_scale`, and `apply_crop` in sequence.
    /// If optional lens correction fails, warn and process the original source.
    /// @param dst
    ///     Destination image buffer.
    /// @param src
    ///     Source image buffer, can be the same as `dst` for in-place
    ///     conversion.
    /// @return
    ///    `true` if processed successfully.
    bool process_buffer( OIIO::ImageBuf &dst, const OIIO::ImageBuf &src );

    /// A convenience single-call method to process an image. Equivalent to
    /// `make_output_path`, `configure`, `load_image`, `process_buffer`,
    /// and `save_image` in sequence.
    /// @param input_filename
    ///     Full path to the file to be converted.
    /// @return
    ///    `true` if processed successfully.
    bool process_image( const std::string &input_filename );

    /// Get the solved white balance multipliers of the currently processed
    /// image. The multipliers become available after calling either of the
    /// two `configure` methods.
    /// @return a reference to the multipliers vector.
    const std::vector<double> &get_WB_multipliers() const;

    /// Get the solved colour transform matrix applied by `apply_matrix` to the
    /// current image. The matrix becomes available after calling either of the two
    /// `configure` methods.
    /// @return a reference to the matrix.
    const std::vector<std::vector<double>> &get_transform_matrix() const;

    // clang-format off

    /// Get the solved input transform matrix of the currently processed image.
    /// The matrix becomes available after calling either of the two
    /// `configure` methods.
    /// @return a reference to the matrix.
    [[deprecated(
        "This method will be removed in v3. "
        "Use `get_transform_matrix()`" )]]
    const std::vector<std::vector<double>> &get_IDT_matrix() const;

    /// Get the solved chromatic adaptation transform matrix of the currently
    /// processed image.
    /// The matrix becomes available after calling either of the two
    /// `configure` methods.
    /// @return a reference to the matrix.
    [[deprecated(
        "This method will be removed in v3. "
        "Use `get_transform_matrix()`" )]]
    const std::vector<std::vector<double>> &get_CAT_matrix() const;

    // clang-format on

private:
    // Solved transform of the current image.
    std::vector<std::vector<double>> _transform_matrix;
    std::vector<std::vector<double>> _idt_matrix;
    std::vector<std::vector<double>> _cat_matrix;
    std::vector<double>              _wb_multipliers;
};

} //namespace util
} //namespace rta
