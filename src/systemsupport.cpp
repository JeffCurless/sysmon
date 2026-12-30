// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

#include "systemsupport.h"

#include <QTextStream>

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstring>
#include <limits>
#include <string_view>

#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

namespace {

constexpr std::uint64_t kSectorSize = 512;

std::string_view trimmed(std::string_view text)
{
    constexpr std::string_view spaces = " \t\r\n";
    const auto first = text.find_first_not_of(spaces);
    if (first == std::string_view::npos)
        return {};
    return text.substr(first, text.find_last_not_of(spaces) - first + 1);
}

// Removes and returns the next whitespace-separated word (empty at the end).
std::string_view nextWord(std::string_view &text)
{
    text = trimmed(text);
    const auto end = std::min(text.find_first_of(" \t\r\n"), text.size());
    const auto word = text.substr(0, end);
    text.remove_prefix(end);
    return word;
}

template <typename T> std::optional<T> toNumber(std::string_view text)
{
    T value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size())
        return std::nullopt;
    return value;
}

// Reports a device that stopped being readable: once, not every second.
void reportFailure(bool &alreadyFailed, bool failedNow, const char *what, const std::string &path)
{
    if (failedNow && !alreadyFailed)
        QTextStream(stdout) << "Could not read " << what << " from " << QString::fromStdString(path) << "\n";
    alreadyFailed = failedNow;
}

// Sectors read and written: fields 3 and 7 of /sys/block/<drive>/stat.
// https://www.kernel.org/doc/html/latest/block/stat.html
std::optional<CounterPair::Reading> readDriveCounters(const std::string &path)
{
    const auto text = readFile(path);
    if (!text)
        return std::nullopt;
    std::string_view rest = *text;
    std::array<std::uint64_t, 7> fields{};
    for (auto &field : fields) {
        const auto value = toNumber<std::uint64_t>(nextWord(rest));
        if (!value)
            return std::nullopt;
        field = *value;
    }
    return CounterPair::Reading{fields[2] * kSectorSize, fields[6] * kSectorSize};
}

QStringList withoutIgnored(const std::vector<std::string> &names, const QStringList &ignore)
{
    QStringList result;
    for (const auto &name : names) {
        const QString text = QString::fromStdString(name);
        if (!ignore.contains(text))
            result << text;
    }
    return result;
}

} // namespace

Roots &roots()
{
    static Roots instance;
    return instance;
}

std::optional<std::string> readFile(const std::string &path)
{
    // Plain system calls: these files are read every second, and QFile's
    // buffering costs more than the read itself.
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return std::nullopt;
    std::string text;
    std::array<char, 4096> buffer;
    ssize_t count = 0;
    do {
        count = ::read(fd, buffer.data(), buffer.size());
        if (count > 0)
            text.append(buffer.data(), static_cast<std::size_t>(count));
    } while (count > 0 || (count < 0 && errno == EINTR));
    ::close(fd);
    if (count < 0)
        return std::nullopt;
    return text;
}

std::optional<std::int64_t> readInteger(const std::string &path)
{
    const auto text = readFile(path);
    return text ? toNumber<std::int64_t>(trimmed(*text)) : std::nullopt;
}

std::vector<std::string> listDirectory(const std::string &path)
{
    std::vector<std::string> names;
    DIR *dir = ::opendir(path.c_str());
    if (dir == nullptr)
        return names;
    while (const dirent *entry = ::readdir(dir)) { // NOLINT(concurrency-mt-unsafe): own DIR
        const std::string_view name = entry->d_name;
        if (name != "." && name != "..")
            names.emplace_back(name);
    }
    ::closedir(dir);
    std::sort(names.begin(), names.end());
    return names;
}

QStringList listDrives(const QStringList &ignore)
{
    auto names = listDirectory(roots().sys + "/block");
    std::erase_if(names, [](const std::string &name) {
        return name.find("loop") != std::string::npos || name.find("ram") != std::string::npos;
    });
    return withoutIgnored(names, ignore);
}

QStringList listInterfaces(const QStringList &ignore)
{
    return withoutIgnored(listDirectory(roots().sys + "/class/net"), ignore);
}

// --- CounterPair ----------------------------------------------------------

Transfer CounterPair::advance(std::optional<Reading> now)
{
    const auto delta = [](std::uint64_t current, std::uint64_t previous) {
        return static_cast<double>(current >= previous ? current - previous : current);
    };
    Transfer result;
    if (now && m_last)
        result = {delta(now->read, m_last->read), delta(now->written, m_last->written)};
    m_last = now;
    return result;
}

// --- DriveIo --------------------------------------------------------------

DriveIo::DriveIo(const QStringList &drives)
{
    for (const auto &name : drives)
        m_drives.push_back({.path = roots().sys + "/block/" + name.toStdString() + "/stat", .counters = {}});
    sample(); // the baseline for the first real sample
}

std::vector<Transfer> DriveIo::sample()
{
    std::vector<Transfer> result;
    result.reserve(m_drives.size());
    for (auto &drive : m_drives) {
        const auto reading = readDriveCounters(drive.path);
        reportFailure(drive.failed, !reading, "disk statistics", drive.path);
        result.push_back(drive.counters.advance(reading));
    }
    return result;
}

// --- NetworkLoad ----------------------------------------------------------

NetworkLoad::NetworkLoad(const QStringList &interfaces)
{
    for (const auto &name : interfaces) {
        const std::string base = roots().sys + "/class/net/" + name.toStdString() + "/statistics/";
        m_interfaces.push_back({.rxPath = base + "rx_bytes", .txPath = base + "tx_bytes", .counters = {}});
    }
    sample(); // the baseline for the first real sample
}

std::vector<Transfer> NetworkLoad::sample()
{
    std::vector<Transfer> result;
    result.reserve(m_interfaces.size());
    for (auto &interface : m_interfaces) {
        const auto rx = readInteger(interface.rxPath);
        const auto tx = readInteger(interface.txPath);
        std::optional<CounterPair::Reading> reading;
        if (rx && tx)
            reading = {static_cast<std::uint64_t>(*rx), static_cast<std::uint64_t>(*tx)};
        reportFailure(interface.failed, !reading, "network counters", interface.rxPath);
        result.push_back(interface.counters.advance(reading));
    }
    return result;
}

// --- CpuLoad --------------------------------------------------------------

CpuLoad::CpuLoad()
{
    for (const auto &core : readCores()) {
        m_names << QString::fromStdString(core.name);
        m_keys.push_back(core.name);
        m_last.emplace_back(Times{});
    }
}

// The "cpuN" lines at the top of /proc/stat (not the all-core "cpu" line).
std::vector<CpuLoad::Core> CpuLoad::readCores()
{
    std::vector<Core> cores;
    const auto text = readFile(roots().proc + "/stat");
    if (!text)
        return cores;
    std::string_view rest = *text;
    while (rest.starts_with("cpu")) {
        const auto end = std::min(rest.find('\n'), rest.size());
        std::string_view line = rest.substr(0, end);
        rest.remove_prefix(std::min(end + 1, rest.size()));

        Core core;
        core.name = nextWord(line);
        if (core.name == "cpu")
            continue;
        for (int field = 1;; ++field) {
            const auto value = toNumber<std::uint64_t>(nextWord(line));
            if (!value)
                break;
            core.times.total += *value;
            if (field == 4 || field == 5) // idle and iowait
                core.times.idle += *value;
        }
        cores.push_back(core);
    }
    return cores;
}

std::vector<double> CpuLoad::sample()
{
    const auto cores = readCores();
    std::vector<double> result;
    result.reserve(m_keys.size());
    for (std::size_t i = 0; i < m_keys.size(); ++i) {
        const auto core = std::find_if(cores.begin(), cores.end(),
                                       [&](const Core &c) { return c.name == m_keys[i]; });
        if (core == cores.end()) { // offline
            m_last[i].reset();
            result.push_back(std::numeric_limits<double>::quiet_NaN());
            continue;
        }
        double percent = 0;
        if (const auto &last = m_last[i]; last && core->times.total > last->total) {
            const auto total = static_cast<double>(core->times.total - last->total);
            // iowait may step backwards slightly, so subtract as signed values
            const auto idle = static_cast<double>(core->times.idle) - static_cast<double>(last->idle);
            percent = std::clamp((total - idle) / total * 100, 0.0, 100.0);
        }
        m_last[i] = core->times;
        result.push_back(percent);
    }
    return result;
}

// --- CPU model, temperature and fan ---------------------------------------

int raspberryPiModel()
{
    const auto text = readFile(roots().proc + "/cpuinfo");
    if (!text)
        return 0;
    const auto start = text->find("\nModel");
    const std::string_view model =
        start != std::string::npos   ? std::string_view(*text).substr(start)
        : text->starts_with("Model") ? std::string_view(*text)
                                     : std::string_view();
    const auto names = [&](std::string_view name) { return model.find(name) != std::string_view::npos; };
    if (names("Compute Module 5") || names("Raspberry Pi 5"))
        return 5;
    if (names("Compute Module 4") || names("Raspberry Pi 4"))
        return 4;
    if (names("Raspberry Pi 3"))
        return 3;
    return 0;
}

std::optional<double> cpuTemperature()
{
    const auto millidegrees = readInteger(roots().sys + "/class/thermal/thermal_zone0/temp");
    if (!millidegrees)
        return std::nullopt;
    return static_cast<double>(*millidegrees) / 1000;
}

double cpuFanSpeed()
{
    const std::string base = roots().sys + "/devices/platform/cooling_fan/hwmon";
    for (const auto &name : listDirectory(base)) {
        std::string path = base;
        path.append("/").append(name).append("/fan1_input");
        if (const auto speed = readInteger(path))
            return static_cast<double>(*speed);
    }
    return 0;
}
