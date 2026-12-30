// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// sysmon's settings, and the defaults worked out from the hardware.
//
// At every start the user's file is layered over renderSettings(detectDefaults()),
// so anything the user hasn't set follows these rules:
//   * lo is hidden from the Network I/O chart.
//   * If the root filesystem is on an NVMe drive, mmcblk0 (SD card / eMMC) is
//     hidden from the Temperature and Disk I/O charts.
//   * On an Argon ONE UP laptop, eth0 is hidden: the CM5 has an Ethernet
//     controller, but the ONE UP doesn't wire it to a port.

#pragma once

#include <QMap>
#include <QString>
#include <QStringList>

#include <optional>
#include <utility>

class ConfigFile;

// Highest GPIO pin on the 40-pin header (BCM numbering), for [cooling] casefan.
inline constexpr int kMaxBcmPin = 27;

struct Settings {
    QStringList tempIgnore;          // drives left off the Temperature chart
    QStringList perfIgnore;          // drives left off the Disk I/O chart
    QStringList deviceIgnore;        // interfaces left off the Network I/O chart
    std::optional<int> caseFan;      // BCM pin of the case fan's tachometer
    QMap<QString, QString> smartctl; // drive -> device type, e.g. "sat"
    QStringList reasons;             // why detected defaults were chosen

    bool operator==(const Settings &) const = default;

    // Reads settings from a loaded file; invalid values are dropped.
    static Settings fromConfig(const ConfigFile &config);
};

// The defaults for this machine.
Settings detectDefaults();

// Settings as sysmon.ini text.  Empty lists are written as "key =", not left
// out, so that they override the built-in defaults.
QString renderSettings(const Settings &settings);

// The disk holding the root filesystem (e.g. "nvme0n1"), or "" if unknown.
QString rootDisk();

// What identified this machine as an Argon ONE UP, or "" if it isn't one.
QString argonOneUpEvidence();

// (manufacturer, product code) from an EDID block, or nullopt if too short.
std::optional<std::pair<QString, int>> edidId(const QByteArray &edid);
