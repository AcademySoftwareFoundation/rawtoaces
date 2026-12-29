# SPDX-License-Identifier: Apache-2.0
# Copyright Contributors to the rawtoaces project.

# Tests the installed pkg-config file, by building the same source as the core
# test, but without using the CMake config files. The util test is not suitable,
# as OpenImageIO.pc does not always provide the location of the fmt headers,
# which OpenImageIO needs.

cmake_minimum_required(VERSION 3.12)

enable_testing()

get_filename_component( rawtoaces_lib_dir "${RAWTOACES_DIR}/../.." ABSOLUTE )
set( rawtoaces_shared_lib
    "${rawtoaces_lib_dir}/${CMAKE_SHARED_LIBRARY_PREFIX}rawtoaces_core${CMAKE_SHARED_LIBRARY_SUFFIX}"
)

# The file is not installed if pkg-config was not found when building rawtoaces.
if( WIN32
    OR NOT EXISTS "${rawtoaces_shared_lib}"
    OR NOT EXISTS "${rawtoaces_lib_dir}/pkgconfig/RAWTOACES.pc" )
    message( STATUS "Skipping the pkg-config test." )
    return()
endif()

find_package( PkgConfig REQUIRED )

# This dependency is not always installed with its own pkg-config file.
pkg_check_modules( rawtoaces_test_oiio OpenImageIO )
if( NOT rawtoaces_test_oiio_FOUND )
    message( STATUS "Skipping the pkg-config test, OpenImageIO.pc not found." )
    return()
endif()

set( ENV{PKG_CONFIG_PATH}
    "${rawtoaces_lib_dir}/pkgconfig:$ENV{PKG_CONFIG_PATH}" )
pkg_check_modules( rawtoaces_pc REQUIRED IMPORTED_TARGET RAWTOACES )

add_executable( test_installed_pkgconfig
    ../core/test_installed_core.cpp
)

target_link_libraries( test_installed_pkgconfig PRIVATE PkgConfig::rawtoaces_pc )

add_test ( NAME test_installed_pkgconfig COMMAND test_installed_pkgconfig )
