// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// Tests for systemsupport.cpp, against a fake /proc and /sys.

#include "testsupport.h"

class TestSystemSupport : public QObject {
    Q_OBJECT

private slots:
    // --- CPU load ---

    void cpuPercentagesAreDeltas()
    {
        const FakeRoot root;
        // user nice system idle iowait irq softirq steal guest guest_nice
        root.write("proc/stat", "cpu  200 0 200 1400 200 0 0 0 0 0\n"
                                "cpu0 100 0 100 700 100 0 0 0 0 0\n"
                                "cpu1 100 0 100 700 100 0 0 0 0 0\n"
                                "intr 12345 0 0\n");
        CpuLoad load;
        QCOMPARE(load.names(), QStringList({"cpu0", "cpu1"})); // not the total
        QCOMPARE(load.sample(), std::vector<double>({20, 20})); // since boot
        root.write("proc/stat", "cpu0 150 0 150 1500 200 0 0 0 0 0\n"
                                "cpu1 600 0 400 800 200 0 0 0 0 0\n");
        QCOMPARE(load.sample(), std::vector<double>({10, 80}));
        QCOMPARE(load.sample(), std::vector<double>({0, 0})); // no time has passed
    }

    void cpuGoesOfflineAndComesBack()
    {
        const FakeRoot root;
        const auto stat = [&](const QList<int> &cores, int busy) {
            QByteArray text;
            for (const int core : cores)
                text += "cpu" + QByteArray::number(core) + " " + QByteArray::number(busy) + " 0 0 100 0 0 0 0 0 0\n";
            root.write("proc/stat", text);
        };
        stat({0, 1, 2}, 0);
        CpuLoad load;
        load.sample();
        stat({0, 1}, 100);
        auto percent = load.sample();
        QCOMPARE(percent[0], 100.0);
        QCOMPARE(percent[1], 100.0);
        QVERIFY(std::isnan(percent[2]));
        stat({0, 1, 2}, 200); // back, but there is no interval for it yet
        QCOMPARE(load.sample(), std::vector<double>({100, 100, 0}));
        stat({0, 1, 2}, 300);
        QCOMPARE(load.sample(), std::vector<double>({100, 100, 100}));
    }

    void cpuRecordedSnapshots()
    {
        const FakeRoot root;
        root.write("proc/stat", fixture("proc/stat.1"));
        CpuLoad load;
        QCOMPARE(load.names(), QStringList({"cpu0", "cpu1", "cpu2", "cpu3"}));
        load.sample();
        root.write("proc/stat", fixture("proc/stat.2"));
        for (const double percent : load.sample())
            QVERIFY(percent >= 0 && percent <= 100);
    }

    void cpuUnreadable()
    {
        const FakeRoot root;
        root.write("proc/stat", "cpu0 1 0 0 1 0 0 0 0 0 0\n");
        CpuLoad load;
        root.remove("proc/stat");
        QVERIFY(std::isnan(load.sample()[0]));
    }

    // --- Drives ---

    void drivesAreDiscovered()
    {
        const FakeRoot root;
        for (const char *name : {"sda", "loop0", "ram15", "zram0", "nvme0n1", "mmcblk0"})
            root.setDrive(name, 0, 0);
        QCOMPARE(listDrives(), QStringList({"mmcblk0", "nvme0n1", "sda"}));
        QCOMPARE(listDrives({"sda", "mmcblk"}), QStringList({"mmcblk0", "nvme0n1"})); // exact names only
    }

    void driveRecordedLine()
    {
        const FakeRoot root;
        root.write("sys/block/nvme0n1/stat",
                   "   39832    18252  2739839    19219    56729    54936  4723276   137214"
                   "        0     9584   158133        0        0        0        0    24929     1699\n");
        DriveIo io({"nvme0n1"});
        root.setDrive("nvme0n1", 2739839 + 100, 4723276 + 2048);
        QCOMPARE(io.sample(), std::vector<Transfer>({{100 * 512, 2048 * 512}}));
        QCOMPARE(io.sample(), std::vector<Transfer>({{0, 0}}));
    }

    void driveShortLine() // older kernels have 11 fields
    {
        const FakeRoot root;
        root.write("sys/block/sda/stat", "0 0 0 0 0 0 0 0 0 0 0\n");
        DriveIo io({"sda"});
        root.write("sys/block/sda/stat", "1 0 8 0 1 0 16 0 0 0 0\n");
        QCOMPARE(io.sample(), std::vector<Transfer>({{8 * 512, 16 * 512}}));
    }

    void driveCounterReset() // unplugged and attached again
    {
        const FakeRoot root;
        root.setDrive("sda", 5000, 9000);
        DriveIo io({"sda"});
        root.setDrive("sda", 100, 300);
        QCOMPARE(io.sample(), std::vector<Transfer>({{100 * 512, 300 * 512}}));
        root.setDrive("sda", 150, 300);
        QCOMPARE(io.sample(), std::vector<Transfer>({{50 * 512, 0}}));
    }

    void driveUnreadableDoesNotSpike()
    {
        const FakeRoot root;
        DriveIo io({"sda"}); // not there yet
        root.setDrive("sda", 5'000'000, 9'000'000);
        QCOMPARE(io.sample(), std::vector<Transfer>({{0, 0}})); // only a baseline
        root.setDrive("sda", 5'000'010, 9'000'020);
        QCOMPARE(io.sample(), std::vector<Transfer>({{10 * 512, 20 * 512}}));
        root.remove("sys/block/sda/stat");
        QCOMPARE(io.sample(), std::vector<Transfer>({{0, 0}}));
        root.setDrive("sda", 5'000'100, 9'000'100);
        QCOMPARE(io.sample(), std::vector<Transfer>({{0, 0}}));
        root.setDrive("sda", 5'000'104, 9'000'108);
        QCOMPARE(io.sample(), std::vector<Transfer>({{4 * 512, 8 * 512}}));
    }

    // --- Network ---

    void interfacesAreDiscovered()
    {
        const FakeRoot root;
        for (const char *name : {"wlan0", "eth0", "lo", "wg0"})
            root.setInterface(name, 0, 0);
        QCOMPARE(listInterfaces(), QStringList({"eth0", "lo", "wg0", "wlan0"}));
        QCOMPARE(listInterfaces({"lo", "eth0"}), QStringList({"wg0", "wlan0"}));
    }

    void networkDeltasAndReset()
    {
        const FakeRoot root;
        root.setInterface("wg0", 7'000'000'000, 500'000);
        NetworkLoad net({"wg0"});
        root.setInterface("wg0", 7'000'250'000, 510'000);
        QCOMPARE(net.sample(), std::vector<Transfer>({{250'000, 10'000}}));
        QCOMPARE(net.sample(), std::vector<Transfer>({{0, 0}}));
        root.setInterface("wg0", 1'000, 2'000); // the VPN restarted
        QCOMPARE(net.sample(), std::vector<Transfer>({{1'000, 2'000}}));
    }

    void networkUnreadableDoesNotSpike()
    {
        const FakeRoot root;
        root.setInterface("wlan0", 1'000'000, 1'000'000);
        NetworkLoad net({"wlan0"});
        root.write("sys/class/net/wlan0/statistics/rx_bytes", "garbage\n");
        QCOMPARE(net.sample(), std::vector<Transfer>({{0, 0}}));
        root.setInterface("wlan0", 1'002'000, 1'001'000);
        QCOMPARE(net.sample(), std::vector<Transfer>({{0, 0}})); // only a baseline
        root.setInterface("wlan0", 1'002'300, 1'001'400);
        QCOMPARE(net.sample(), std::vector<Transfer>({{300, 400}}));
    }

    // --- CPU model, temperature and fan ---

    void model_data()
    {
        QTest::addColumn<QByteArray>("cpuinfo");
        QTest::addColumn<int>("expected");
        const auto row = [](const char *name, int model) {
            QTest::newRow(name) << QByteArray("processor\t: 0\nModel\t\t: ") + name + "\n" << model;
        };
        row("Raspberry Pi 5 Model B Rev 1.0", 5);
        row("Raspberry Pi Compute Module 5 Rev 1.0", 5);
        row("Raspberry Pi 4 Model B Rev 1.4", 4);
        row("Raspberry Pi Compute Module 4 Rev 1.0", 4);
        row("Raspberry Pi 3 Model B Plus Rev 1.3", 3);
        row("Some Other Board", 0);
        QTest::newRow("recorded CM5") << fixture("proc/cpuinfo.cm5") << 5;
        QTest::newRow("empty") << QByteArray() << 0;
    }
    void model()
    {
        QFETCH(QByteArray, cpuinfo);
        const FakeRoot root;
        root.write("proc/cpuinfo", cpuinfo);
        QTEST(raspberryPiModel(), "expected");
    }

    void temperature()
    {
        const FakeRoot root;
        QVERIFY(!cpuTemperature());
        root.write("sys/class/thermal/thermal_zone0/temp", "garbage\n");
        QVERIFY(!cpuTemperature());
        root.write("sys/class/thermal/thermal_zone0/temp", "47350\n");
        QCOMPARE(cpuTemperature().value(), 47.35);
    }

    void fanSpeed()
    {
        const FakeRoot root;
        QCOMPARE(cpuFanSpeed(), 0.0);
        root.write("sys/devices/platform/cooling_fan/hwmon/hwmon5/fan1_input", "2345\n");
        QCOMPARE(cpuFanSpeed(), 2345.0);
        root.write("sys/devices/platform/cooling_fan/hwmon/hwmon5/fan1_input", "garbage\n");
        QCOMPARE(cpuFanSpeed(), 0.0);
    }
};

QTEST_GUILESS_MAIN(TestSystemSupport)
#include "test_systemsupport.moc"
