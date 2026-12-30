// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// Shared by the tests: a fake /proc and /sys, so that no real hardware is
// touched and the tests also run on machines that aren't a Raspberry Pi.

#pragma once

#include "systemsupport.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include <cmath>

inline QByteArray fixture(const QString &name)
{
    QFile file(QStringLiteral(SOURCE_DIR "/tests/fixtures/") + name);
    if (!file.open(QIODevice::ReadOnly))
        qFatal("missing fixture %s", qPrintable(name));
    return file.readAll();
}

// Points roots() at an empty temporary directory while it exists.
class FakeRoot {
public:
    FakeRoot()
    {
        roots() = {.proc = path("proc").toStdString(), .sys = path("sys").toStdString()};
    }
    ~FakeRoot() { roots() = {}; }
    FakeRoot(const FakeRoot &) = delete;
    FakeRoot &operator=(const FakeRoot &) = delete;

    QString path(const QString &relative) const { return m_dir.filePath(relative); }

    void write(const QString &relative, const QByteArray &content) const
    {
        mkdir(QFileInfo(relative).path());
        QFile file(path(relative));
        if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size())
            qFatal("cannot write %s", qPrintable(file.fileName()));
    }
    void mkdir(const QString &relative) const { QDir().mkpath(path(relative)); }
    void link(const QString &target, const QString &relative) const
    {
        mkdir(QFileInfo(relative).path());
        QFile::link(path(target), path(relative));
    }
    void remove(const QString &relative) const { QFile::remove(path(relative)); }

    // A drive's I/O counters, in sectors.
    void setDrive(const QString &name, quint64 read, quint64 written) const
    {
        write("sys/block/" + name + "/stat",
              QByteArray("   1 0 ") + QByteArray::number(read) + " 0 1 0 " + QByteArray::number(written)
                  + " 0 0 0 0 0 0 0 0 0 0\n");
    }
    void setInterface(const QString &name, quint64 rx, quint64 tx) const
    {
        write("sys/class/net/" + name + "/statistics/rx_bytes", QByteArray::number(rx) + "\n");
        write("sys/class/net/" + name + "/statistics/tx_bytes", QByteArray::number(tx) + "\n");
    }
    // Gives an NVMe drive a kernel temperature sensor.
    void addSensor(const QString &drive, const QByteArray &millidegrees) const
    {
        mkdir("sys/devices/" + drive);
        link("sys/devices/" + drive, "sys/block/" + drive + "/device");
        write("sys/class/hwmon/hwmon1/name", "nvme\n");
        write("sys/class/hwmon/hwmon1/temp1_input", millidegrees + "\n");
        link("sys/devices/" + drive, "sys/class/hwmon/hwmon1/device");
    }

private:
    QTemporaryDir m_dir;
};

// Puts a stand-in for sudo first in PATH.  It logs its arguments, one line per
// run, and then runs the given shell commands.
class FakeSudo {
public:
    explicit FakeSudo(const QByteArray &script) : m_path(qgetenv("PATH"))
    {
        QFile file(m_dir.filePath("sudo"));
        if (!file.open(QIODevice::WriteOnly))
            qFatal("cannot write the fake sudo");
        file.write("#!/bin/sh\nprintf '%s\\n' \"$*\" >> '" + m_dir.filePath("log").toUtf8() + "'\n" + script);
        file.close();
        file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        qputenv("PATH", m_dir.path().toUtf8() + ":" + m_path);
    }
    ~FakeSudo() { qputenv("PATH", m_path); }
    FakeSudo(const FakeSudo &) = delete;
    FakeSudo &operator=(const FakeSudo &) = delete;

    QStringList calls() const
    {
        QFile log(m_dir.filePath("log"));
        if (!log.open(QIODevice::ReadOnly))
            return {};
        return QString::fromUtf8(log.readAll()).split('\n', Qt::SkipEmptyParts);
    }
    // Shell command that prints a file from tests/fixtures.
    static QByteArray print(const QByteArray &name)
    {
        return "cat '" SOURCE_DIR "/tests/fixtures/" + name + "'\n";
    }

private:
    QTemporaryDir m_dir;
    QByteArray m_path;
};
