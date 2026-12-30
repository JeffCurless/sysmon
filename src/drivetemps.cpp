// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

#include "drivetemps.h"

#include "systemsupport.h"

#include <QProcess>
#include <QRegularExpression>
#include <QTextStream>
#include <QThreadPool>
#include <QTimer>

#include <filesystem>
#include <limits>

namespace {

constexpr double kUnknown = std::numeric_limits<double>::quiet_NaN();

// The hwmon temperature file belonging to a drive, or "" if it has none.
std::string findSensor(const QString &drive)
{
    namespace fs = std::filesystem;
    std::error_code error;
    const fs::path device = fs::canonical(roots().sys + "/block/" + drive.toStdString() + "/device", error);
    if (error)
        return {};
    const std::string base = roots().sys + "/class/hwmon/";
    for (const auto &name : listDirectory(base)) {
        const std::string dir = base + name;
        const auto type = readFile(dir + "/name");
        if (!type || (*type != "nvme\n" && *type != "drivetemp\n"))
            continue;
        const fs::path owner = fs::canonical(dir + "/device", error);
        if (!error && owner == device && readInteger(dir + "/temp1_input"))
            return dir + "/temp1_input";
    }
    return {};
}

} // namespace

struct DriveTemps::Sensor {
    std::string path;
    std::atomic<double> temperature = kUnknown;
    std::atomic<bool> busy = false;
};

std::optional<QString> smartctlDeviceType(const QString &setting)
{
    // Types look like: sat  sat,12  nvme  usbjmicron,0  megaraid,3  areca,1/2
    static const QRegularExpression pattern(QStringLiteral(
        R"(\A\s*(?:-d\s*|--device=)([A-Za-z0-9_+,/][A-Za-z0-9_+,/-]{0,31})\s*\z)"));
    const auto match = pattern.match(setting);
    if (!match.hasMatch())
        return std::nullopt;
    return match.captured(1);
}

std::optional<double> parseSmartctlTemperature(const QByteArray &output)
{
    const auto lines = output.split('\n');
    const std::pair<const char *, int> sources[] = {{"Temperature:", 1}, {"194", 9}, {"190", 9}};
    for (const auto &[prefix, column] : sources) {
        for (const auto &line : lines) {
            if (!line.startsWith(prefix))
                continue;
            const auto words = line.simplified().split(' ');
            bool ok = false;
            const double value = words.value(column).toDouble(&ok);
            if (ok)
                return value;
            break; // only the first matching line counts
        }
    }
    return std::nullopt;
}

DriveTemps::DriveTemps(const QStringList &drives, const QHash<QString, QString> &smartctlSettings,
                       QObject *parent)
    : QObject(parent)
{
    for (const auto &name : drives) {
        Drive drive{.name = name, .deviceType = {}, .sensor = {}, .smartctlTemperature = kUnknown};
        const QString setting = smartctlSettings.value(name.toLower());
        if (const auto type = smartctlDeviceType(setting))
            drive.deviceType = *type;
        else if (!setting.isEmpty())
            QTextStream(stdout) << "Ignoring [smartctl] " << name << " = " << setting
                                << ": only '-d TYPE' is allowed\n";
        const std::string path = findSensor(name);
        if (!path.empty()) {
            drive.sensor = std::make_shared<Sensor>();
            drive.sensor->path = path;
        } else if (name.startsWith(QLatin1String("mmcblk"))) {
            drive.unsupported = true;
        }
        m_drives.push_back(std::move(drive));
    }
}

DriveTemps::~DriveTemps()
{
    if (m_process != nullptr) {
        // QProcess's destructor would wait for smartctl to finish, freezing the
        // window as it closes.  Let the process end on its own instead; the
        // object deletes itself then, or is abandoned if sysmon exits first.
        m_process->disconnect();
        m_process->setParent(nullptr);
        connect(m_process, &QProcess::finished, m_process, &QObject::deleteLater);
    }
}

void DriveTemps::poll()
{
    for (const auto &drive : m_drives) {
        if (!drive.sensor || drive.sensor->busy.exchange(true))
            continue;
        QThreadPool::globalInstance()->start([sensor = drive.sensor] {
            const auto millidegrees = readInteger(sensor->path);
            sensor->temperature = millidegrees ? static_cast<double>(*millidegrees) / 1000 : 0.0;
            sensor->busy = false;
        });
    }
    if (!m_smartctlOff && m_process == nullptr
        && (!m_sinceSmartctl.isValid() || m_sinceSmartctl.elapsed() >= kSmartctlPeriodMs)) {
        m_sinceSmartctl.start();
        startSmartctl(0);
    }
}

std::vector<double> DriveTemps::temperatures() const
{
    std::vector<double> result;
    result.reserve(m_drives.size());
    for (const auto &drive : m_drives) {
        if (drive.sensor)
            result.push_back(drive.sensor->temperature);
        else if (drive.unsupported || m_smartctlOff)
            result.push_back(0);
        else
            result.push_back(drive.smartctlTemperature);
    }
    return result;
}

bool DriveTemps::usesKernelSensor(int index) const
{
    return m_drives.at(static_cast<std::size_t>(index)).sensor != nullptr;
}

// Runs smartctl for the first drive at or after index that needs it.  Each run
// starts the next when it finishes, so they never run at the same time.
void DriveTemps::startSmartctl(std::size_t index)
{
    while (index < m_drives.size() && (m_drives[index].sensor || m_drives[index].unsupported))
        ++index;
    if (index >= m_drives.size())
        return;

    const Drive &drive = m_drives[index];
    // -n: never ask for a password; fail at once instead.
    QStringList arguments{QStringLiteral("-n"), QStringLiteral("smartctl")};
    if (!drive.deviceType.isEmpty())
        arguments << QStringLiteral("-d") << drive.deviceType;
    arguments << QStringLiteral("-A") << QStringLiteral("/dev/") + drive.name;

    m_process = new QProcess(this);
    m_process->setStandardInputFile(QProcess::nullDevice());
    connect(m_process, &QProcess::finished, this, [this, index] { smartctlFinished(index, true); });
    connect(m_process, &QProcess::errorOccurred, this, [this, index](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            smartctlFinished(index, false);
    });
    // Give up on a drive that doesn't answer.  smartctl runs as root, so the
    // kill may not be allowed; then nothing else starts until it ends itself.
    QTimer::singleShot(kSmartctlTimeoutMs, m_process, [process = m_process] { process->kill(); });
    m_process->start(QStringLiteral("sudo"), arguments);
}

void DriveTemps::smartctlFinished(std::size_t index, bool ran)
{
    QProcess *process = std::exchange(m_process, nullptr);
    process->deleteLater();
    if (!ran) {
        smartctlFailed(QStringLiteral("could not run sudo: %1").arg(process->errorString()));
        return;
    }
    const QByteArray output = process->readAllStandardOutput();
    const bool crashed = process->exitStatus() != QProcess::NormalExit; // killed: may work next time
    // smartctl's exit status is a bitmask, often non-zero after a good read.
    // But it always prints a banner, so failing silently means it never ran:
    // sudo refused, or smartctl isn't installed.
    if (!crashed && process->exitCode() != 0 && output.trimmed().isEmpty()) {
        QString detail = QString::fromLocal8Bit(process->readAllStandardError()).trimmed();
        if (detail.isEmpty())
            detail = QStringLiteral("exit status %1").arg(process->exitCode());
        smartctlFailed(QStringLiteral("'sudo -n smartctl' failed: %1").arg(detail));
        return;
    }
    m_drives[index].smartctlTemperature = parseSmartctlTemperature(output).value_or(0.0);
    startSmartctl(index + 1);
}

void DriveTemps::smartctlFailed(const QString &reason)
{
    m_smartctlOff = true;
    QTextStream(stdout) << "Drive temperatures from smartctl are off: " << reason << "\n";
    emit smartctlUnavailable(reason);
}
