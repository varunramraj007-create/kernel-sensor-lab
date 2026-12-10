# ESP-IDF project: build with  idf.py build  (after  . ~/esp/esp-idf/export.sh)
cmake_minimum_required(VERSION 3.16)

# Our shared components (sensors, dht22, ksl_proto) live in firmware/components.
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../components")

# Build only main and what it needs: faster and smaller (works on IDF v5 and v6).
set(COMPONENTS main)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(ksl_sensors_print)
