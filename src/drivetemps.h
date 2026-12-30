// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// Drive temperatures, read as cheaply as each drive allows.
//
// 1. The kernel's own sensor (hwmon "nvme", or "drivetemp" for SATA) when the
//    drive has one: a small file that needs no root.  It is read on a thread,
//    because the drive may take a while to answer.
// 2. Otherwise `sudo -n smartctl -A`, every kSmartctlPeriodMs.  Starting sudo
//    and smartctl costs far more than everything else sysmon does in a second.
// 3. SD cards and eMMC (mmcblk*) have no temperature that either can read, so
//    they are 0 without trying.

#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QStringList>

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class QProcess;

// Checks a [smartctl] setting.  smartctl runs as root, so the only option
// accepted is a device type (-d TYPE, -dTYPE or --device=TYPE).  Returns TYPE,
// or nullopt for anything else.
std::optional<QString> smartctlDeviceType(const QString &setting);

// Temperature from `smartctl -A` output: the NVMe "Temperature:" line, else
// SMART attribute 194, else 190; nullopt if there is none.
std::optional<double> parseSmartctlTemperature(const QByteArray &output);

class DriveTemps : public QObject {
    Q_OBJECT

public:
    static constexpr int kSmartctlPeriodMs = 5000;
    static constexpr int kSmartctlTimeoutMs = 5000;

    // smartctlSettings: the [smartctl] section, drive -> "-d TYPE".
    DriveTemps(const QStringList &drives, const QHash<QString, QString> &smartctlSettings,
               QObject *parent = nullptr);
    ~DriveTemps() override;
    DriveTemps(const DriveTemps &) = delete;
    DriveTemps &operator=(const DriveTemps &) = delete;

    // Starts any reading that is due, without waiting for it.
    void poll();

    // The latest finished readings, in the order the drives were given: NaN
    // before a drive's first one, 0 if its temperature can't be read.
    std::vector<double> temperatures() const;

    // True if this drive is read from a kernel sensor rather than smartctl.
    bool usesKernelSensor(int index) const;

signals:
    // smartctl can't be run at all (sudo wants a password, or it isn't
    // installed), so it won't be tried again.  Emitted at most once.
    void smartctlUnavailable(const QString &reason);

private:
    struct Sensor; // shared with the reading thread, which may outlive this object
    struct Drive {
        QString name;
        QString deviceType;             // for smartctl -d; may be empty
        std::shared_ptr<Sensor> sensor; // null: use smartctl
        bool unsupported = false;       // SD card or eMMC
        double smartctlTemperature;
    };

    void startSmartctl(std::size_t index);
    void smartctlFinished(std::size_t index, bool ran);
    void smartctlFailed(const QString &reason);

    std::vector<Drive> m_drives;
    QProcess *m_process = nullptr; // the smartctl run in progress
    QElapsedTimer m_sinceSmartctl; // since the last round of smartctl runs began
    bool m_smartctlOff = false;
};
