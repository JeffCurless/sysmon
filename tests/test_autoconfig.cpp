// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// Tests for autoconfig.cpp, against a fake /proc and /sys.

#include "autoconfig.h"
#include "configfile.h"
#include "testsupport.h"

namespace {

const QByteArray kCm5 = "Model\t\t: Raspberry Pi Compute Module 5 Lite Rev 1.0\n";
const QByteArray kPi5 = "Model\t\t: Raspberry Pi 5 Model B Rev 1.0\n";

// Puts the root filesystem on disk, or on a partition of it.
void setRootDisk(const FakeRoot &root, const QString &disk, const QString &partition, const QString &device)
{
    root.write("proc/self/mountinfo", "22 1 0:21 / /proc rw - proc proc rw\n25 1 " + device.toUtf8()
                                          + " / / rw,noatime - ext4 /dev/root rw\n");
    QString target = "sys/devices/fake/block/" + disk;
    if (!partition.isEmpty()) {
        target += "/" + partition;
        root.write(target + "/partition", "2\n");
    }
    root.mkdir(target);
    root.link(target, "sys/dev/block/" + device);
}

void addUsb(const FakeRoot &root, const QByteArray &vendor, const QByteArray &product)
{
    root.write("sys/bus/usb/devices/1-1.7/idVendor", vendor + "\n");
    root.write("sys/bus/usb/devices/1-1.7/idProduct", product + "\n");
}

QByteArray makeEdid(const char *manufacturer, int product)
{
    int packed = 0;
    for (const char letter : QByteArray(manufacturer))
        packed = (packed << 5) | (letter - 'A' + 1);
    QByteArray edid(128, '\0');
    edid[8] = static_cast<char>(packed >> 8);
    edid[9] = static_cast<char>(packed & 0xFF);
    edid[10] = static_cast<char>(product & 0xFF);
    edid[11] = static_cast<char>(product >> 8);
    return edid;
}

} // namespace

class TestAutoconfig : public QObject {
    Q_OBJECT

private slots:
    void findsRootDisk_data()
    {
        QTest::addColumn<QString>("disk");
        QTest::addColumn<QString>("partition");
        QTest::addColumn<QString>("device");
        QTest::newRow("NVMe") << "nvme0n1" << "nvme0n1p2" << "259:2";
        QTest::newRow("SD card") << "mmcblk0" << "mmcblk0p2" << "179:2";
        QTest::newRow("whole disk") << "sda" << "" << "8:0";
    }
    void findsRootDisk()
    {
        QFETCH(QString, disk);
        QFETCH(QString, partition);
        QFETCH(QString, device);
        const FakeRoot root;
        setRootDisk(root, disk, partition, device);
        QCOMPARE(rootDisk(), disk);
        QCOMPARE(detectDefaults().tempIgnore, disk == "nvme0n1" ? QStringList("mmcblk0") : QStringList());
        QCOMPARE(detectDefaults().perfIgnore, detectDefaults().tempIgnore);
    }

    void unknownRootDisk()
    {
        const FakeRoot root;
        QCOMPARE(rootDisk(), QString());
        root.write("proc/self/mountinfo", "25 1 0:99 / / rw - overlay overlay rw\n");
        QCOMPARE(rootDisk(), QString());
        QCOMPARE(detectDefaults(), Settings{.deviceIgnore = {"lo"}});
    }

    void oneUpByKeyboard()
    {
        const FakeRoot root;
        root.write("proc/cpuinfo", kCm5);
        addUsb(root, "6080", "8061");
        QCOMPARE(argonOneUpEvidence(), QString("built-in keyboard"));
        QCOMPARE(detectDefaults().deviceIgnore, QStringList({"lo", "eth0"}));
        root.write("proc/cpuinfo", kPi5); // the same keyboard on a Pi 5 isn't one
        QCOMPARE(argonOneUpEvidence(), QString());
        QCOMPARE(detectDefaults().deviceIgnore, QStringList("lo"));
    }

    void oneUpByPanel()
    {
        const FakeRoot root;
        root.write("proc/cpuinfo", kCm5);
        addUsb(root, "046d", "c52b");
        root.write("sys/class/drm/card1-HDMI-A-1/edid", makeEdid("BOE", 0x0999));
        root.write("sys/class/drm/card1-HDMI-A-2/edid", QByteArray(10, '\0'));
        QCOMPARE(argonOneUpEvidence(), QString()); // some other CM5 machine
        root.write("sys/class/drm/card1-HDMI-A-2/edid", makeEdid("BOE", 0x088B));
        QCOMPARE(argonOneUpEvidence(), QString("built-in display"));
    }

    void renderedSettingsReadBack()
    {
        const Settings settings{.tempIgnore = {"mmcblk0"},
                                .perfIgnore = {},
                                .deviceIgnore = {"lo", "wg0"},
                                .caseFan = 18,
                                .smartctl = {{"sda", "sat"}, {"sdb", "usbjmicron,0"}}};
        // the defaults show that the empty perf_ignore overrides them
        const ConfigFile config("/nonexistent", "[drive]\nperf_ignore = sda\n");
        QCOMPARE(Settings::fromConfig(config).perfIgnore, QStringList("sda"));
        QTemporaryDir dir;
        QFile file(dir.filePath("sysmon.ini"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(renderSettings(settings).toUtf8());
        file.close();
        const ConfigFile saved(file.fileName(), "[drive]\nperf_ignore = sda\n");
        QVERIFY(saved.errors().isEmpty());
        QCOMPARE(Settings::fromConfig(saved), settings);
    }

    void unsetOptionsAreCommentedOut()
    {
        const ConfigFile config("/nonexistent", renderSettings({}));
        QVERIFY(config.errors().isEmpty());
        QVERIFY(!config.value("cooling", "casefan"));
        QVERIFY(config.section("smartctl").isEmpty());
    }

    void invalidValuesAreDropped()
    {
        const ConfigFile config("/nonexistent", "[cooling]\ncasefan = 99\n[smartctl]\nsda = -s off\nsdb = -d sat\n");
        const Settings settings = Settings::fromConfig(config);
        QVERIFY(!settings.caseFan);
        QCOMPARE(settings.smartctl, (QMap<QString, QString>{{"sdb", "sat"}}));
    }

    void sampleFile() // the sysmon.ini shipped as an example
    {
        const ConfigFile config(SOURCE_DIR "/sysmon.ini");
        QVERIFY(config.errors().isEmpty());
        QCOMPARE(Settings::fromConfig(config), (Settings{.tempIgnore = {"mmcblk0"},
                                                         .perfIgnore = {"mmcblk0"},
                                                         .deviceIgnore = {"lo", "eth0"}}));
    }
};

QTEST_GUILESS_MAIN(TestAutoconfig)
#include "test_autoconfig.moc"
