# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Jeff Curless
# See the LICENSE file in the project root for the full license text.

cmake_minimum_required(VERSION 3.22)

# debian/changelog is the only place the version is set.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS debian/changelog)
file(STRINGS debian/changelog changelog_top LIMIT_COUNT 1)
if(NOT changelog_top MATCHES "^sysmon \\(([^)]+)\\)")
    message(FATAL_ERROR "cannot read the version from debian/changelog")
endif()
set(SYSMON_VERSION "${CMAKE_MATCH_1}")

project(sysmon LANGUAGES CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON) # for clang-tidy
option(SYSMON_WERROR "Treat compiler warnings as errors" OFF)

include(GNUInstallDirs)
include(CTest) # defines BUILD_TESTING
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets)

# Everything but main(), so that the tests can link it.
add_library(sysmon_core STATIC
    src/autoconfig.cpp src/autoconfig.h
    src/configfile.cpp src/configfile.h
    src/drivetemps.cpp src/drivetemps.h
    src/fanspeed.cpp src/fanspeed.h
    src/monitorwindow.cpp src/monitorwindow.h
    src/rollingchart.cpp src/rollingchart.h
    src/settingsdialog.cpp src/settingsdialog.h
    src/systemsupport.cpp src/systemsupport.h
    src/userconfig.cpp src/userconfig.h)
target_include_directories(sysmon_core PUBLIC src)
target_compile_definitions(sysmon_core PUBLIC SYSMON_VERSION="${SYSMON_VERSION}")
target_compile_options(sysmon_core PUBLIC -Wall -Wextra -Wpedantic -Wshadow
    $<$<BOOL:${SYSMON_WERROR}>:-Werror>)
# Not for the tests: Qt's QTRY_ macros don't pass it.
target_compile_options(sysmon_core PRIVATE -Wconversion)
target_link_libraries(sysmon_core PUBLIC Qt6::Widgets)

# Must match the PNGs written by icons/make_icons.cpp and the list in src/main.cpp.
set(ICON_SIZES 16 22 24 32 48 64 128 256)
set(icon_files)
foreach(size IN LISTS ICON_SIZES)
    list(APPEND icon_files icons/sysmon${size}x${size}.png)
endforeach()

add_executable(sysmon src/main.cpp)
target_link_libraries(sysmon PRIVATE sysmon_core)
qt_add_resources(sysmon icons PREFIX / FILES ${icon_files})

install(TARGETS sysmon RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES debian/sysmon.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
set(icon_dir ${CMAKE_INSTALL_DATADIR}/icons/hicolor)
install(FILES icons/sysmonicon.svg DESTINATION ${icon_dir}/scalable/apps RENAME sysmon.svg)
foreach(size IN LISTS ICON_SIZES)
    install(FILES icons/sysmon${size}x${size}.png DESTINATION ${icon_dir}/${size}x${size}/apps RENAME sysmon.png)
endforeach()

# Regenerates the PNGs after the SVG changes: cmake --build build -t icons
add_executable(make_icons EXCLUDE_FROM_ALL icons/make_icons.cpp)
target_link_libraries(make_icons PRIVATE Qt6::Gui)
add_custom_target(icons COMMAND make_icons ${CMAKE_SOURCE_DIR}/icons ${ICON_SIZES})

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
