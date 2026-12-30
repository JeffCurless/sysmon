// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// Tests for configfile.cpp: it must never fail, and must read files the way
// the Python version (configparser) did.

#include "configfile.h"
#include "testsupport.h"

class TestConfigFile : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;

    QString write(const QByteArray &text)
    {
        const QString path = m_dir.filePath("sysmon.ini");
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            qFatal("cannot write %s", qPrintable(path));
        file.write(text);
        return path;
    }

    const QByteArray m_sample = "[drive]\n    temp_ignore = mmcblk0, sda\n    perf_ignore = \"mmcblk0\"\n\n"
                                "[cooling]\n    casefan = 18\n\n[smartctl]\n    sda = -d sat\n";

private slots:
    void values()
    {
        const ConfigFile config(write(m_sample));
        QCOMPARE(config.value("cooling", "casefan"), QString("18"));
        QCOMPARE(config.value("cooling", "CaseFan"), QString("18")); // keys ignore case
        QCOMPARE(config.value("smartctl", "sda"), QString("-d sat"));
        QCOMPARE(config.value("drive", "perf_ignore"), QString("mmcblk0"));
        QVERIFY(!config.value("cooling", "nokey"));
        QVERIFY(!config.value("nosection", "casefan"));
        QCOMPARE(config.section("smartctl"), (QMap<QString, QString>{{"sda", "-d sat"}}));
        QVERIFY(config.errors().isEmpty());
    }

    void lists()
    {
        const ConfigFile config(write(m_sample + "[network]\na =\nb = \"lo,eth0\", ,wg0\n"));
        QCOMPARE(config.list("drive", "temp_ignore"), QStringList({"mmcblk0", "sda"}));
        QCOMPARE(config.list("network", "a"), QStringList());
        QCOMPARE(config.list("network", "b"), QStringList({"lo", "eth0", "wg0"}));
        QCOMPARE(config.list("network", "missing"), QStringList());
    }

    void syntax()
    {
        const ConfigFile config(write("# comment\n[a]\nx: 1\n; comment\n  y = 2 # not a comment\n"
                                      "z = one,\n    two,\n\n    # comment\n    three\nw = 50%%\nv = 50%\n"));
        QCOMPARE(config.value("a", "x"), QString("1\ny = 2 # not a comment")); // indented: continues x
        QVERIFY(!config.value("a", "y"));
        QCOMPARE(config.list("a", "z"), QStringList({"one", "two", "three"}));
        QCOMPARE(config.value("a", "w"), QString("50%"));
        QVERIFY(!config.value("a", "v")); // configparser rejects a lone %
    }

    void missingFile()
    {
        const ConfigFile config(m_dir.filePath("missing.ini"), "[network]\ndevice_ignore = lo\n");
        QCOMPARE(config.list("network", "device_ignore"), QStringList("lo"));
        QVERIFY(config.errors().isEmpty());
    }

    void fileOverridesDefaultsKeyByKey()
    {
        const ConfigFile config(write("[network]\ndevice_ignore =\n"),
                                "[network]\ndevice_ignore = lo\n[drive]\ntemp_ignore = mmcblk0\n");
        QCOMPARE(config.list("network", "device_ignore"), QStringList()); // empty still overrides
        QCOMPARE(config.list("drive", "temp_ignore"), QStringList("mmcblk0"));
    }

    void duplicateKeyStopsReading()
    {
        const ConfigFile config(SOURCE_DIR "/tests/fixtures/test.ini"); // has sda twice on purpose
        QCOMPARE(config.errors().size(), 1);
        QVERIFY(config.errors()[0].contains("already exists") && config.errors()[0].contains("test.ini"));
        QCOMPARE(config.value("temperature", "ignore"), QString("mmcblk0"));
        QCOMPARE(config.value("smartctl", "sda"), QString("foobar"));
        QVERIFY(!config.value("smartctl", "sdb"));
    }

    void unusableFiles_data()
    {
        QTest::addColumn<QByteArray>("text");
        QTest::newRow("not an INI file") << QByteArray("this is not an ini file\n[a]\nx = 1\n");
        QTest::newRow("binary") << QByteArray("[a]\nx = \xff\xfe\n");
        QTest::newRow("section twice") << QByteArray("[b]\n[b]\n[a]\nx = 1\n");
    }
    void unusableFiles()
    {
        QFETCH(QByteArray, text);
        const ConfigFile config(write(text), "[a]\nx = default\n");
        QCOMPARE(config.errors().size(), 1);
        QCOMPARE(config.value("a", "x"), QString("default"));
    }

    void badLineIsSkipped()
    {
        const ConfigFile config(write("[a]\nnonsense\nx = 1\n= 3\n  y = 2\n"));
        QCOMPARE(config.errors().size(), 2);
        QCOMPARE(config.value("a", "x"), QString("1"));
        QCOMPARE(config.value("a", "y"), QString("2"));
    }
};

QTEST_GUILESS_MAIN(TestConfigFile)
#include "test_configfile.moc"
