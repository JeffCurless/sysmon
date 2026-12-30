// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// Reading hardware data from the kernel: CPU load, model, temperature and fan
// speed, per-drive I/O, and per-interface network throughput.
//
// Kernel files are found through roots() so the tests can use a fake /proc and
// /sys.  Nothing here throws: a value that can't be read is std::nullopt, NaN
// or zero, as documented on each function.

#pragma once

#include <QString>
#include <QStringList>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Where the kernel's file systems are mounted.  Paths are built when an object
// is created, so tests must set these first.
struct Roots {
    std::string proc = "/proc";
    std::string sys = "/sys";
};
Roots &roots();

// Contents of a small file, or nullopt if it can't be read.
std::optional<std::string> readFile(const std::string &path);

// First integer in a small file, or nullopt if it can't be read or parsed.
std::optional<std::int64_t> readInteger(const std::string &path);

// Names in a directory, sorted ("." and ".." left out); empty if unreadable.
std::vector<std::string> listDirectory(const std::string &path);

// Drives in /sys/block, sorted, without loop/ram/zram devices or those in ignore.
QStringList listDrives(const QStringList &ignore = {});

// Network interfaces in /sys/class/net, sorted, without those in ignore.
QStringList listInterfaces(const QStringList &ignore = {});

// Bytes moved in each direction during one interval.
struct Transfer {
    double read = 0;    // read from a drive, or received by an interface
    double written = 0; // written to a drive, or sent by an interface
    bool operator==(const Transfer &) const = default;
};

// Turns a pair of cumulative kernel counters into per-interval amounts.
//
// An amount is only reported between two good readings; after a failed one
// (including at startup) that interval is zero and the next good reading is the
// new baseline, so a counter's whole total never shows up as a spike.  A counter
// that goes backwards restarted from zero (device re-attached, VPN restarted).
class CounterPair {
public:
    struct Reading {
        std::uint64_t read;
        std::uint64_t written;
    };
    Transfer advance(std::optional<Reading> now);

private:
    std::optional<Reading> m_last;
};

// Bytes read and written by each drive, from /sys/block/<drive>/stat.
class DriveIo {
public:
    explicit DriveIo(const QStringList &drives);
    // Per drive, in the order given: the amount since the previous call.
    std::vector<Transfer> sample();

private:
    struct Drive {
        std::string path;
        CounterPair counters;
        bool failed = false; // already reported as unreadable
    };
    std::vector<Drive> m_drives;
};

// Bytes received and sent by each interface, from /sys/class/net/<if>/statistics.
class NetworkLoad {
public:
    explicit NetworkLoad(const QStringList &interfaces);
    // Per interface, in the order given: the amount since the previous call.
    std::vector<Transfer> sample();

private:
    struct Interface {
        std::string rxPath;
        std::string txPath;
        CounterPair counters;
        bool failed = false; // already reported as unreadable
    };
    std::vector<Interface> m_interfaces;
};

// Per-core CPU utilization, from /proc/stat.
class CpuLoad {
public:
    CpuLoad();
    // The cores online when this was created, e.g. "cpu0".
    const QStringList &names() const { return m_names; }
    // Percent busy per core since the previous call (since boot, the first time).
    // An offline core is NaN; one that has just come back is 0 for one interval.
    std::vector<double> sample();

private:
    struct Times {
        std::uint64_t total = 0;
        std::uint64_t idle = 0;
    };
    struct Core {
        std::string name;
        Times times;
    };
    static std::vector<Core> readCores();

    QStringList m_names;
    std::vector<std::string> m_keys;            // m_names, for matching /proc/stat
    std::vector<std::optional<Times>> m_last;   // nullopt: was offline
};

// Raspberry Pi model from /proc/cpuinfo: 5, 4 or 3 (Compute Modules count as
// their board equivalent), or 0 if unknown.
int raspberryPiModel();

// CPU temperature in degrees C, or nullopt if the sensor can't be read.
std::optional<double> cpuTemperature();

// Speed of the Pi 5's cooling fan in RPM; 0 if it can't be read.
double cpuFanSpeed();
