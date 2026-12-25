# SPDX-License-Identifier: Apache-2.0
# Copyright Contributors to the rawtoaces project.

cmake_minimum_required(VERSION 3.12)

# Enable coverage for all test targets if coverage is enabled
if( ENABLE_COVERAGE AND COVERAGE_SUPPORTED )
    message(STATUS "Enabling code coverage for test targets")
    
    # Helper function to setup coverage for test targets
    function(setup_test_coverage target_name)
        setup_coverage_flags(${target_name})
    endfunction()
else()
    # Dummy function when coverage is disabled
    function(setup_test_coverage target_name)
        # Do nothing
    endfunction()
endif()

# Lets the tests find their data regardless of the build directory location.
add_compile_definitions( RTA_TEST_MATERIALS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/materials" )

################################################################################

add_executable (
	Test_usage_example_core
	usage_example_core.cpp
    test_utils.cpp
    test_data_helpers.cpp
    test_data_helpers.h
)

target_link_libraries(
    Test_usage_example_core
    PUBLIC
        ${RAWTOACES_CORE_LIB}
        OpenImageIO::OpenImageIO
    PRIVATE
        nlohmann_json::nlohmann_json
)

setup_test_coverage(Test_usage_example_core)
add_test ( NAME Test_usage_example_core COMMAND Test_usage_example_core )

################################################################################
add_executable (
	Test_usage_example_util
	usage_example_util.cpp
    test_data_helpers.cpp
    test_data_helpers.h
)

target_link_libraries(
    Test_usage_example_util
    PUBLIC
        ${RAWTOACES_UTIL_LIB}
        OpenImageIO::OpenImageIO
    PRIVATE
        nlohmann_json::nlohmann_json
)

setup_test_coverage(Test_usage_example_util)
add_test ( NAME Test_usage_example_util COMMAND Test_usage_example_util )

################################################################################
add_executable (
	Test_SpectralData
	test_SpectralData.cpp
	test_utils.cpp
    test_data_helpers.cpp
    test_data_helpers.h
)

target_link_libraries(
    Test_SpectralData
    PUBLIC
        ${RAWTOACES_CORE_LIB}
        OpenImageIO::OpenImageIO
    PRIVATE
        nlohmann_json::nlohmann_json
)

setup_test_coverage(Test_SpectralData)
add_test ( NAME Test_SpectralData COMMAND Test_SpectralData )

################################################################################

add_executable (
	Test_IDT
	testIDT.cpp
	test_utils.cpp
    test_data_helpers.cpp
    test_data_helpers.h
    ../src/cpp/misc/pragma.h
)

target_link_libraries(
    Test_IDT
    PUBLIC
        ${RAWTOACES_CORE_LIB}
        OpenImageIO::OpenImageIO
    PRIVATE
        nlohmann_json::nlohmann_json
)

setup_test_coverage(Test_IDT)
add_test ( NAME Test_IDT COMMAND Test_IDT )

################################################################################

add_executable (
	Test_Illum
	testIllum.cpp
)

target_link_libraries(
    Test_Illum
    PUBLIC
        ${RAWTOACES_CORE_LIB}
        OpenImageIO::OpenImageIO
)

setup_test_coverage(Test_Illum)
add_test ( NAME Test_Illum COMMAND Test_Illum )

################################################################################

add_executable (
	Test_DNGIdt
	testDNGIdt.cpp
	test_utils.cpp
    test_data_helpers.cpp
    test_data_helpers.h
    ../src/cpp/misc/pragma.h
)

target_link_libraries(
    Test_DNGIdt
    PUBLIC
        ${RAWTOACES_CORE_LIB}
        OpenImageIO::OpenImageIO
    PRIVATE
        nlohmann_json::nlohmann_json
)

setup_test_coverage(Test_DNGIdt)
add_test ( NAME Test_DNGIdt COMMAND Test_DNGIdt )

################################################################################

add_executable (
	Test_Math
	testMath.cpp
 
    # for testing stderr
    test_data_helpers.cpp
    test_data_helpers.h
    test_utils.cpp
)

target_link_libraries(
    Test_Math
    PUBLIC
        ${RAWTOACES_CORE_LIB}
        OpenImageIO::OpenImageIO
    PRIVATE
        nlohmann_json::nlohmann_json
)

setup_test_coverage(Test_Math)
add_test ( NAME Test_Math  COMMAND Test_Math )

################################################################################

add_executable (
    Test_Logic
    testLogic.cpp
)

target_link_libraries(
    Test_Logic
    PUBLIC
        ${RAWTOACES_CORE_LIB}
        OpenImageIO::OpenImageIO
)

setup_test_coverage(Test_Logic)
add_test ( NAME Test_Logic COMMAND Test_Logic )

################################################################################

add_executable (
	Test_Misc
	testMisc.cpp
    ../src/cpp/misc/helpers.cpp
    ../src/cpp/misc/helpers.h
)

target_link_libraries(
    Test_Misc
    PUBLIC
        ${RAWTOACES_CORE_LIB}
        OpenImageIO::OpenImageIO
)

setup_test_coverage(Test_Misc)
add_test ( NAME Test_Misc COMMAND Test_Misc )

################################################################################

add_executable (
	Test_UsageTimer
	testUsageTimer.cpp
	test_utils.cpp
    test_data_helpers.cpp
    test_data_helpers.h
    ../src/cpp/misc/helpers.cpp
    ../src/cpp/misc/helpers.h
)

target_link_libraries(
    Test_UsageTimer
    PUBLIC
        ${RAWTOACES_UTIL_LIB}
        OpenImageIO::OpenImageIO
    PRIVATE
        nlohmann_json::nlohmann_json
)

setup_test_coverage(Test_UsageTimer)
add_test ( NAME Test_UsageTimer COMMAND Test_UsageTimer )

################################################################################

add_executable (
    Test_Cache
    testCache.cpp
    test_utils.cpp
    test_data_helpers.cpp
    test_data_helpers.h
)

target_link_libraries(
        Test_Cache
    PUBLIC
        ${RAWTOACES_UTIL_LIB}
        OpenImageIO::OpenImageIO
    PRIVATE
        nlohmann_json::nlohmann_json
)

setup_test_coverage(Test_Cache)
add_test ( NAME Test_Cache COMMAND Test_Cache )

################################################################################

add_executable (
    Test_Exiftool
    testExiftool.cpp
    test_utils.cpp
    test_data_helpers.cpp
    test_data_helpers.h
)

target_link_libraries(
        Test_Exiftool
    PUBLIC
        ${RAWTOACES_UTIL_LIB}
        OpenImageIO::OpenImageIO
    PRIVATE
        nlohmann_json::nlohmann_json
)

setup_test_coverage(Test_Exiftool)
add_test ( NAME Test_Exiftool COMMAND Test_Exiftool )

################################################################################

if ( RTA_ENABLE_LENSFUN )

    add_executable (
        Test_LensCorrection
        testLensCorrection.cpp
        test_utils.cpp
        test_data_helpers.cpp
        test_data_helpers.h
    )

    target_link_libraries(
            Test_LensCorrection
        PUBLIC
            ${RAWTOACES_UTIL_LIB}
            OpenImageIO::OpenImageIO
        PRIVATE
            nlohmann_json::nlohmann_json
    )

    setup_test_coverage(Test_LensCorrection)
    add_test ( NAME Test_LensCorrection COMMAND Test_LensCorrection )

endif ( RTA_ENABLE_LENSFUN )

################################################################################

add_executable (
    Test_ColourTransforms
    testColourTransforms.cpp
    test_utils.cpp
    test_data_helpers.cpp
    test_data_helpers.h
)

target_link_libraries(
        Test_ColourTransforms
    PUBLIC
        ${RAWTOACES_UTIL_LIB}
        OpenImageIO::OpenImageIO
    PRIVATE
        nlohmann_json::nlohmann_json
)

setup_test_coverage(Test_ColourTransforms)
add_test ( NAME Test_ColourTransforms COMMAND Test_ColourTransforms )

################################################################################

add_executable (
	Test_ImageConverter
	test_image_converter.cpp
	test_utils.cpp
	test_utils_image_converter.cpp
	test_data_helpers.cpp
	test_data_helpers.h
)

target_link_libraries(
    Test_ImageConverter
    PUBLIC
        ${RAWTOACES_UTIL_LIB}
        OpenImageIO::OpenImageIO
    PRIVATE
        nlohmann_json::nlohmann_json
)

if ( RTA_ENABLE_LENSFUN )
    target_compile_definitions(Test_ImageConverter PRIVATE RTA_ENABLE_LENSFUN=1 )
endif ( RTA_ENABLE_LENSFUN )

setup_test_coverage(Test_ImageConverter)
add_test ( NAME Test_ImageConverter COMMAND Test_ImageConverter )

################################################################################
# Python tests
if(RTA_BUILD_PYTHON_BINDINGS)
    if(Python_EXECUTABLE)
        add_test(
            NAME Test_Python_ImageConverter
            COMMAND ${Python_EXECUTABLE} -m pytest ${CMAKE_CURRENT_SOURCE_DIR}/python/test_image_converter.py -v
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        )
        add_test(
            NAME Test_Python_CoreBindings
            COMMAND ${Python_EXECUTABLE} -m pytest ${CMAKE_CURRENT_SOURCE_DIR}/python/test_core_bindings.py -v
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        )

        # Set environment for Python test to find the compiled module
        # Handle both single-config (Linux/macOS) and multi-config (Windows) generators
        if(WIN32)
            set( TEST_PYTHONPATH "${CMAKE_BINARY_DIR}/src/cpp/bindings/Release;${CMAKE_BINARY_DIR}/src/cpp/bindings;$ENV{PYTHONPATH}" )
        else()
            set( TEST_PYTHONPATH "${CMAKE_BINARY_DIR}/src/cpp/bindings;$ENV{PYTHONPATH}" )
        endif()

        set_tests_properties(Test_Python_CoreBindings PROPERTIES
            ENVIRONMENT "PYTHONPATH=${TEST_PYTHONPATH}"
        )    

        set_tests_properties(Test_Python_ImageConverter PROPERTIES
            ENVIRONMENT "PYTHONPATH=${TEST_PYTHONPATH};RTA_ENABLE_LENSFUN=${RTA_ENABLE_LENSFUN}"
        )
    endif()
endif()

################################################################################
# Coverage report generation
if( ENABLE_COVERAGE AND COVERAGE_SUPPORTED )
    generate_coverage_report()
endif()
