#! /bin/bash

# SPDX-License-Identifier: Apache-2.0
# Copyright Contributors to the rawtoaces project.

# Execute from the build directory of the CLI tool

set -ex
RAWTOACES_DATA_PATH="$(realpath "../../../_deps/rawtoaces_data-src/data")"
export RAWTOACES_DATA_PATH

image_dir="$(realpath "$(dirname "$0")/materials")"
image_file1="${image_dir}/BatteryPark.NEF"
image_file2="${image_dir}/blackmagic_cinema_camera_cinemadng.dng"

# The tool does not report missing files as an error, so check them here.
test -d "${RAWTOACES_DATA_PATH}"
test -f "${image_file1}"
test -f "${image_file2}"

./rawtoaces --overwrite ${image_file1} --wb-method metadata --mat-method spectral
./rawtoaces --overwrite ${image_file1} --wb-method illuminant --illuminant 3200K --mat-method spectral
./rawtoaces --overwrite ${image_file1} --wb-method illuminant --illuminant D55 --mat-method spectral
./rawtoaces --overwrite ${image_file1} --wb-method illuminant --illuminant ISO7589 --mat-method spectral
./rawtoaces --overwrite ${image_file1} --wb-method custom --custom-wb 2.0 1.0 1.5 1.0 --mat-method spectral
./rawtoaces --overwrite ${image_file1} --wb-method metadata --mat-method metadata
./rawtoaces --overwrite ${image_file1} --wb-method metadata --mat-method custom --custom-mat 1 0 0 0 1 0 0 0 1
./rawtoaces --overwrite ${image_file2} --wb-method metadata --mat-method metadata
./rawtoaces --overwrite ${image_file2} --wb-method metadata --mat-method custom --custom-mat 1 0 0 0 1 0 0 0 1
