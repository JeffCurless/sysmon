# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Jeff Curless
# See the LICENSE file in the project root for the full license text.

find_package(Qt6 6.4 REQUIRED COMPONENTS Test)

foreach(name
        test_systemsupport test_drivetemps test_fanspeed test_configfile
        test_autoconfig test_userconfig test_rollingchart test_settingsdialog
        test_monitorwindow)
    add_executable(${name} ${name}.cpp testsupport.h)
    target_link_libraries(${name} PRIVATE sysmon_core Qt6::Test)
    # The tests leave out settings on purpose.
    target_compile_options(${name} PRIVATE -Wno-missing-field-initializers)
    target_compile_definitions(${name} PRIVATE SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_PLATFORMTHEME=")
endforeach()

# The options that work without a display.
add_test(NAME version_option COMMAND sysmon --version)
set_tests_properties(version_option PROPERTIES PASS_REGULAR_EXPRESSION "^sysmon ${SYSMON_VERSION}\n$")
add_test(NAME print_defaults_option COMMAND sysmon --print-defaults)
set_tests_properties(print_defaults_option PROPERTIES PASS_REGULAR_EXPRESSION "device_ignore = lo")
add_test(NAME desktop_file_and_icons COMMAND ${CMAKE_COMMAND}
    -DSOURCE_DIR=${CMAKE_SOURCE_DIR} "-DICON_SIZES=${ICON_SIZES}" -P ${CMAKE_CURRENT_SOURCE_DIR}/check_icons.cmake)
