// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

#include "userconfig.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTextStream>

namespace userconfig {

QString path()
{
    QString base = qEnvironmentVariable("XDG_CONFIG_HOME");
    if (base.isEmpty())
        base = QDir::homePath() + QStringLiteral("/.config");
    return base + QStringLiteral("/sysmon/sysmon.ini");
}

bool migrate(const QString &userPath, const QString &systemPath)
{
    if (QFileInfo::exists(userPath) || !QFileInfo(systemPath).isFile())
        return false;
    QTextStream out(stdout);
    QFile system(systemPath);
    QString error;
    if (!system.open(QIODevice::ReadOnly))
        error = system.errorString();
    else if (save(userPath, QString::fromUtf8(system.readAll()), error)) {
        out << "Copied " << systemPath << " to " << userPath << "; sysmon's settings are now per user\n";
        return true;
    }
    out << "Could not copy " << systemPath << " to " << userPath << ": " << error << "\n";
    return false;
}

bool save(const QString &path, const QString &text, QString &error)
{
    if (!QDir().mkpath(QFileInfo(path).path())) {
        error = QStringLiteral("cannot create %1").arg(QFileInfo(path).path());
        return false;
    }
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther);
        file.write(text.toUtf8());
        if (file.commit())
            return true;
    }
    error = file.errorString();
    return false;
}

} // namespace userconfig
