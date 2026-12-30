// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

#include "autoconfig.h"

#include "configfile.h"
#include "drivetemps.h"
#include "systemsupport.h"

#include <QDate>

#include <filesystem>
#include <sstream>

namespace {

// The CM5 module alone can't be told apart from other carrier boards, so a
// ONE UP is a CM5 with the laptop's own keyboard or panel (seen on a production
// unit, 2026).
constexpr const char *kOneUpKeyboardVendor = "6080\n";
constexpr const char *kOneUpKeyboardProducts[] = {"8060\n", "8061\n"};
const std::pair<QString, int> kOneUpPanel{QStringLiteral("BOE"), 0x088B};

bool isComputeModule5()
{
    std::istringstream cpuinfo(readFile(roots().proc + "/cpuinfo").value_or(""));
    for (std::string line; std::getline(cpuinfo, line);) {
        if (line.starts_with("Model") && line.find("Compute Module 5") != std::string::npos)
            return true;
    }
    return false;
}

bool hasOneUpKeyboard()
{
    const std::string base = roots().sys + "/bus/usb/devices/";
    for (const auto &device : listDirectory(base)) {
        const std::string dir = base + device;
        if (readFile(dir + "/idVendor") != kOneUpKeyboardVendor)
            continue;
        const auto product = readFile(dir + "/idProduct");
        for (const char *known : kOneUpKeyboardProducts) {
            if (product == known)
                return true;
        }
    }
    return false;
}

bool hasOneUpPanel()
{
    const std::string base = roots().sys + "/class/drm/";
    for (const auto &connector : listDirectory(base)) {
        std::string path = base;
        path.append(connector).append("/edid");
        const auto edid = readFile(path);
        if (edid && edidId(QByteArray::fromStdString(*edid)) == kOneUpPanel)
            return true;
    }
    return false;
}

} // namespace

std::optional<std::pair<QString, int>> edidId(const QByteArray &edid)
{
    if (edid.size() < 128)
        return std::nullopt;
    const auto byte = [&](qsizetype i) { return static_cast<unsigned char>(edid[i]); };
    // Three letters of five bits each, "A" = 1; then a little-endian product code.
    const int packed = (byte(8) << 8) | byte(9);
    QString manufacturer;
    for (const int shift : {10, 5, 0})
        manufacturer += QChar(((packed >> shift) & 0x1F) + 'A' - 1);
    return std::pair(manufacturer, byte(10) | (byte(11) << 8));
}

QString rootDisk()
{
    namespace fs = std::filesystem;
    // The device number, rather than the source path, also works when the root
    // is shown as /dev/root or was mounted by PARTUUID.
    std::istringstream mounts(readFile(roots().proc + "/self/mountinfo").value_or(""));
    for (std::string line; std::getline(mounts, line);) {
        std::istringstream fields(line);
        std::string id;
        std::string parent;
        std::string device; // MAJ:MIN
        std::string root;
        std::string mountPoint;
        fields >> id >> parent >> device >> root >> mountPoint;
        if (mountPoint != "/")
            continue;
        std::error_code error;
        fs::path block = fs::canonical(roots().sys + "/dev/block/" + device, error);
        if (error)
            return {};
        if (fs::exists(block / "partition", error))
            block = block.parent_path(); // partition -> its disk
        return QString::fromStdString(block.filename().string());
    }
    return {};
}

QString argonOneUpEvidence()
{
    if (!isComputeModule5())
        return {};
    if (hasOneUpKeyboard())
        return QStringLiteral("built-in keyboard");
    if (hasOneUpPanel())
        return QStringLiteral("built-in display");
    return {};
}

Settings detectDefaults()
{
    Settings result;
    result.deviceIgnore << QStringLiteral("lo");
    if (const QString disk = rootDisk(); disk.startsWith(QLatin1String("nvme"))) {
        result.tempIgnore << QStringLiteral("mmcblk0");
        result.perfIgnore << QStringLiteral("mmcblk0");
        result.reasons << QStringLiteral("root filesystem is on %1, so mmcblk0 is hidden").arg(disk);
    }
    if (const QString evidence = argonOneUpEvidence(); !evidence.isEmpty()) {
        result.deviceIgnore << QStringLiteral("eth0");
        result.reasons
            << QStringLiteral("Argon ONE UP detected (%1), so its unconnected eth0 is hidden").arg(evidence);
    }
    return result;
}

Settings Settings::fromConfig(const ConfigFile &config)
{
    Settings result;
    result.tempIgnore = config.list(QStringLiteral("drive"), QStringLiteral("temp_ignore"));
    result.perfIgnore = config.list(QStringLiteral("drive"), QStringLiteral("perf_ignore"));
    result.deviceIgnore = config.list(QStringLiteral("network"), QStringLiteral("device_ignore"));
    bool ok = false;
    const int pin = config.value(QStringLiteral("cooling"), QStringLiteral("casefan")).value_or(QString()).toInt(&ok);
    if (ok && pin >= 0 && pin <= kMaxBcmPin)
        result.caseFan = pin;
    const auto smartctl = config.section(QStringLiteral("smartctl"));
    for (const auto &[drive, setting] : smartctl.asKeyValueRange()) {
        if (const auto type = smartctlDeviceType(setting))
            result.smartctl.insert(drive, *type);
    }
    return result;
}

QString renderSettings(const Settings &settings)
{
    const QString today = QDate::currentDate().toString(Qt::ISODate);
    const QString comma = QStringLiteral(", ");
    QString origin;
    if (settings.reasons.isEmpty()) {
        origin = QStringLiteral("# Written by sysmon on %1.\n").arg(today);
    } else {
        origin = QStringLiteral("# Generated by sysmon on %1; detected:\n").arg(today);
        for (const auto &reason : settings.reasons)
            origin += QStringLiteral("#   - %1\n").arg(reason);
    }
    const QString caseFan = settings.caseFan
                                ? QStringLiteral("[cooling]\n    casefan = %1").arg(*settings.caseFan)
                                : QStringLiteral("#[cooling]\n#    casefan = 18");
    QString smartctl = QStringLiteral("#[smartctl]\n#    sda = -d sat\n");
    if (!settings.smartctl.isEmpty()) {
        smartctl = QStringLiteral("[smartctl]\n");
        for (const auto &[drive, type] : settings.smartctl.asKeyValueRange())
            smartctl += QStringLiteral("    %1 = -d %2\n").arg(drive, type);
    }
    return QStringLiteral(R"(#
# sysmon settings for this user.  Edit them with File -> Settings in sysmon,
# or by hand.  Anything not set here falls back to sysmon's built-in
# defaults, which are worked out from the hardware at every start.
#
%1#

#
# Drives to leave off the Temperature chart (temp_ignore) and the Disk I/O
# chart (perf_ignore).  SD cards and eMMC (mmcblk0) have no temperature
# sensor.  Use exact device names as listed in /sys/block.
#
[drive]
    temp_ignore = %2
    perf_ignore = %3

#
# Network interfaces to leave off the Network I/O chart, such as the
# loopback interface (lo) or an unused port.  Use exact interface names
# as listed in /sys/class/net.
#
[network]
    device_ignore = %4

#
# A case fan with a tachometer on a GPIO pin (BCM numbering, 0-27).
# Only shown on a Raspberry Pi 5 / CM5.
#
%5

#
# smartctl device type for drives that need one (for example "-d sat" for
# a USB-SATA bridge).  Only "-d TYPE" is accepted.
#
%6)")
        .arg(origin, settings.tempIgnore.join(comma), settings.perfIgnore.join(comma),
             settings.deviceIgnore.join(comma), caseFan, smartctl);
}
