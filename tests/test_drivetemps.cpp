// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// Tests for drivetemps.cpp, with a fake sudo and fake kernel sensors.

#include "drivetemps.h"
#include "testsupport.h"

#include <QSignalSpy>

class TestDriveTemps : public QObject {
    Q_OBJECT

private slots:
    void parsesSmartctlOutput_data()
    {
        QTest::addColumn<QByteArray>("output");
        QTest::addColumn<double>("expected"); // -1: none
        QTest::newRow("NVMe") << fixture("smartctl/nvme0n1.txt") << 40.0;
        QTest::newRow("attribute 194") << fixture("smartctl/sata_194.txt") << 35.0;
        QTest::newRow("attribute 190") << fixture("smartctl/usb_bridge_190.txt") << 31.0;
        QTest::newRow("SD card") << fixture("smartctl/mmcblk0.txt") << -1.0;
        QTest::newRow("194 before 190")
            << fixture("smartctl/sata_194.txt").replace("-       35 (Min/Max 18/48)", "-       42 (Min/Max 18/48)")
            << 42.0;
        QTest::newRow("not a number")
            << QByteArray("194 Temperature_Celsius     0x0022   035   048   000    Old_age   Always       -       -\n")
            << -1.0;
        QTest::newRow("empty") << QByteArray() << -1.0;
    }
    void parsesSmartctlOutput()
    {
        QFETCH(QByteArray, output);
        QTEST(parseSmartctlTemperature(output).value_or(-1.0), "expected");
    }

    void acceptsOnlyDeviceTypes_data()
    {
        QTest::addColumn<QString>("setting");
        QTest::addColumn<QString>("expected"); // empty: rejected
        const auto row = [](const QString &setting, const QString &type) {
            QTest::newRow(qPrintable("'" + setting + "'")) << setting << type;
        };
        row("-d sat", "sat");
        row("-dsat", "sat");
        row("--device=nvme", "nvme");
        row("-d sat,12", "sat,12");
        row("-d usbjmicron,0", "usbjmicron,0");
        row("-d areca,1/2", "areca,1/2");
        for (const char *bad : {"", "-s off", "-t long", "--set=standby,now", "-B /etc/shadow", "-d sat -t long", "-d",
                                "-d -s", "-d--set", "-d sat;reboot", "-d $(reboot)", "-d sat`id`", "\"unterminated",
                                "-d sat\n-s off"})
            row(bad, "");
        row("-d " + QString(40, 'x'), "");
    }
    void acceptsOnlyDeviceTypes()
    {
        QFETCH(QString, setting);
        QTEST(smartctlDeviceType(setting).value_or(QString()), "expected");
    }

    void kernelSensorIsUsedInsteadOfSudo()
    {
        const FakeRoot root;
        root.addSensor("nvme0n1", "39850");
        const FakeSudo sudo("");
        DriveTemps temps({"nvme0n1"}, {});
        QVERIFY(temps.usesKernelSensor(0));
        QVERIFY(std::isnan(temps.temperatures()[0])); // nothing read yet
        temps.poll();
        QTRY_COMPARE(temps.temperatures()[0], 39.85);
        root.write("sys/class/hwmon/hwmon1/temp1_input", "garbage\n");
        temps.poll();
        QTRY_COMPARE(temps.temperatures()[0], 0.0);
        QCOMPARE(sudo.calls(), QStringList());
    }

    void anotherDrivesSensorIsNotUsed()
    {
        const FakeRoot root;
        root.addSensor("nvme0n1", "39850");
        root.mkdir("sys/devices/sda");
        root.link("sys/devices/sda", "sys/block/sda/device");
        const DriveTemps temps({"sda"}, {});
        QVERIFY(!temps.usesKernelSensor(0));
    }

    void sdCardsAreNotTried()
    {
        const FakeRoot root;
        const FakeSudo sudo(FakeSudo::print("smartctl/mmcblk0.txt"));
        DriveTemps temps({"mmcblk0"}, {});
        temps.poll();
        QTest::qWait(100);
        QCOMPARE(temps.temperatures(), std::vector<double>({0}));
        QCOMPARE(sudo.calls(), QStringList());
    }

    void smartctlCommandLines()
    {
        const FakeRoot root;
        const FakeSudo sudo(FakeSudo::print("smartctl/sata_194.txt") + "exit 4\n"); // a warning, not a failure
        DriveTemps temps({"sda", "sdb", "sdc"}, {{"sdb", "-d sat"}, {"sdc", "-s off"}});
        QSignalSpy unavailable(&temps, &DriveTemps::smartctlUnavailable);
        temps.poll();
        temps.poll(); // one is already running
        QTRY_COMPARE(temps.temperatures(), std::vector<double>({35, 35, 35}));
        temps.poll(); // not due again yet
        QTest::qWait(100);
        QCOMPARE(sudo.calls(), QStringList({"-n smartctl -A /dev/sda", "-n smartctl -d sat -A /dev/sdb",
                                            "-n smartctl -A /dev/sdc"})); // the bad setting is left out
        QCOMPARE(unavailable.count(), 0);
    }

    void stopsWhenSmartctlCannotRun_data()
    {
        QTest::addColumn<QByteArray>("script");
        QTest::addColumn<QString>("reason");
        QTest::newRow("password needed") << QByteArray("echo 'sudo: a password is required' >&2; exit 1\n")
                                         << "a password is required";
        QTest::newRow("silent") << QByteArray("exit 1\n") << "exit status 1";
    }
    void stopsWhenSmartctlCannotRun()
    {
        QFETCH(QByteArray, script);
        QFETCH(QString, reason);
        const FakeRoot root;
        const FakeSudo sudo(script);
        DriveTemps temps({"sda", "sdb"}, {});
        QSignalSpy unavailable(&temps, &DriveTemps::smartctlUnavailable);
        temps.poll();
        QTRY_COMPARE(unavailable.count(), 1);
        QVERIFY(unavailable[0][0].toString().contains(reason));
        temps.poll();
        QTest::qWait(100);
        QCOMPARE(sudo.calls().size(), 1); // asked once, not per drive
        QCOMPARE(temps.temperatures(), std::vector<double>({0, 0}));
    }

    void stopsWithoutSudo()
    {
        const FakeRoot root;
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", "/nonexistent");
        DriveTemps temps({"sda"}, {});
        QSignalSpy unavailable(&temps, &DriveTemps::smartctlUnavailable);
        temps.poll();
        QTRY_COMPARE(unavailable.count(), 1);
        qputenv("PATH", path);
        QVERIFY(unavailable[0][0].toString().contains("could not run sudo"));
    }

    void closingDoesNotWaitForSmartctl()
    {
        const FakeRoot root;
        const FakeSudo sudo("exec sleep 3\n");
        auto temps = std::make_unique<DriveTemps>(QStringList("sda"), QHash<QString, QString>());
        temps->poll();
        QTRY_COMPARE(sudo.calls().size(), 1);
        QElapsedTimer timer;
        timer.start();
        temps.reset();
        QVERIFY(timer.elapsed() < 500);
    }
};

QTEST_GUILESS_MAIN(TestDriveTemps)
#include "test_drivetemps.moc"
