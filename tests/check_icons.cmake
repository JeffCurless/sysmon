# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Jeff Curless
# See the LICENSE file in the project root for the full license text.

# Checks that every icon really has the size in its name, and that the menu
# entry uses the icon's installed name.
foreach(size IN LISTS ICON_SIZES)
    file(READ ${SOURCE_DIR}/icons/sysmon${size}x${size}.png header LIMIT 24 HEX)
    math(EXPR expected "${size}" OUTPUT_FORMAT HEXADECIMAL)
    string(SUBSTRING ${header} 32 8 width)
    string(SUBSTRING ${header} 40 8 height)
    math(EXPR width "0x${width}" OUTPUT_FORMAT HEXADECIMAL)
    math(EXPR height "0x${height}" OUTPUT_FORMAT HEXADECIMAL)
    if(NOT width STREQUAL expected OR NOT height STREQUAL expected)
        message(FATAL_ERROR "sysmon${size}x${size}.png is ${width} x ${height}")
    endif()
endforeach()
file(STRINGS ${SOURCE_DIR}/debian/sysmon.desktop icon REGEX "^Icon=")
if(NOT icon STREQUAL "Icon=sysmon")
    message(FATAL_ERROR "unexpected ${icon} in sysmon.desktop")
endif()
