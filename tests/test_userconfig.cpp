// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// Tests for userconfig.cpp: where settings live, migration, and saving.

#include "testsupport.h"
#include "userconfig.h"

class TestUserConfig : public QObject {
    Q_OBJECT

    static QByteArray read(const QString &path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("(unreadable)");
    }

private slots:
    void path()
    {
        qputenv("XDG_CONFIG_HOME", "/some/where");
        QCOMPARE(userconfig::path(), QString("/some/where/sysmon/sysmon.ini"));
        qunsetenv("XDG_CONFIG_HOME");
        QCOMPARE(userconfig::path(), QDir::homePath() + "/.config/sysmon/sysmon.ini");
    }

    void migratesOnce()
    {
        const FakeRoot root;
        const QString system = root.path("etc/sysmon.ini");
        const QString user = root.path("home/sysmon/sysmon.ini");
        QVERIFY(!userconfig::migrate(user, system)); // nothing to copy
        QVERIFY(!QFile::exists(user));
        root.write("etc/sysmon.ini", "first");
        QVERIFY(userconfig::migrate(user, system));
        QCOMPARE(read(user), QByteArray("first"));
        root.write("etc/sysmon.ini", "second");
        QVERIFY(!userconfig::migrate(user, system)); // the user's file wins from now on
        QCOMPARE(read(user), QByteArray("first"));
    }

    void savesAtomically()
    {
        const QTemporaryDir dir;
        const QString path = dir.filePath("new/dir/sysmon.ini");
        QString error;
        QVERIFY(userconfig::save(path, "first\n", error));
        QVERIFY(userconfig::save(path, "second °C\n", error));
        QCOMPARE(read(path), QByteArray("second °C\n"));
        QCOMPARE(QDir(dir.filePath("new/dir")).entryList(QDir::Files | QDir::Hidden), QStringList("sysmon.ini"));
        const auto permissions = QFile::permissions(path);
        QVERIFY(permissions & QFile::ReadOther);
        QVERIFY(!(permissions & (QFile::WriteOther | QFile::WriteGroup)));
    }

    void saveFailure()
    {
        const FakeRoot root;
        root.write("file", "");
        QString error;
        QVERIFY(!userconfig::save(root.path("file/sysmon.ini"), "text", error));
        QVERIFY(!error.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestUserConfig)
#include "test_userconfig.moc"
