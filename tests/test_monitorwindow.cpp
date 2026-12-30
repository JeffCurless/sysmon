// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// Tests that run the real main window against fake hardware, with settings in
// a temporary directory so the user's own are never touched.

#include "monitorwindow.h"
#include "rollingchart.h"
#include "testsupport.h"

#include <QDesktopServices>
#include <QMenuBar>
#include <QMessageBox>

// Receives URLs instead of the web browser.
class UrlCatcher : public QObject {
    Q_OBJECT

public:
    QList<QUrl> urls;
public slots:
    void open(const QUrl &url) { urls << url; }
};

class TestMonitorWindow : public QObject {
    Q_OBJECT

    std::unique_ptr<FakeRoot> m_root;

    // A window on a fake Pi 5, using this sysmon.ini.
    std::unique_ptr<MonitorWindow> open(const QByteArray &ini, int refreshMs = 1000) const
    {
        m_root->write("sysmon.ini", ini);
        return openWindow(refreshMs);
    }
    std::unique_ptr<MonitorWindow> openWindow(int refreshMs = 1000) const
    {
        auto window = std::make_unique<MonitorWindow>(
            MonitorWindow::Options{.configPath = m_root->path("sysmon.ini"),
                                   .systemConfigPath = m_root->path("etc-sysmon.ini"),
                                   .refreshMs = refreshMs});
        window->show();
        if (!QTest::qWaitForWindowExposed(window.get()))
            qFatal("the window did not appear");
        QCoreApplication::processEvents();
        return window;
    }
    static QStringList names(const MonitorWindow &window, const char *chart)
    {
        return window.chart(chart)->seriesNames();
    }
    static QAction *menuAction(const MonitorWindow &window, const QString &menu, const QString &item)
    {
        for (const QAction *top : window.menuBar()->actions()) {
            if (top->text() != menu)
                continue;
            for (QAction *action : top->menu()->actions()) {
                if (action->text() == item)
                    return action;
            }
        }
        qFatal("no menu item %s", qPrintable(item));
    }
    QVariant saved(const QString &key) const
    {
        return QSettings("sysmon", "sysmon").value(key);
    }

private slots:
    void init()
    {
        m_root.reset(); // before the new one: its destructor restores the real paths
        m_root = std::make_unique<FakeRoot>();
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_root->path("settings"));
        m_root->write("proc/cpuinfo", fixture("proc/cpuinfo.cm5"));
        m_root->write("proc/stat", fixture("proc/stat.1"));
        m_root->write("sys/class/thermal/thermal_zone0/temp", "45000\n");
        m_root->write("sys/devices/platform/cooling_fan/hwmon/hwmon5/fan1_input", "2500\n");
        for (const char *drive : {"mmcblk0", "nvme0n1"})
            m_root->setDrive(drive, 0, 0);
        for (const char *interface : {"lo", "wlan0"})
            m_root->setInterface(interface, 0, 0);
        m_root->addSensor("nvme0n1", "39850");
    }

    // --- Which charts and lines there are ---

    void filtersUseExactNames()
    {
        const auto window = open("[drive]\ntemp_ignore = mmcblk0\nperf_ignore = mmcblk\n");
        QCOMPARE(names(*window, "temperature"), QStringList({"CPU", "nvme0n1"}));
        QVERIFY(names(*window, "disk_io").contains("mmcblk0 Read"));
        QCOMPARE(names(*window, "network_io"), QStringList({"wlan0 Read", "wlan0 Write"})); // lo by default
        QCOMPARE(names(*window, "cpu_utilization"), QStringList({"cpu0", "cpu1", "cpu2", "cpu3"}));
        QCOMPARE(names(*window, "fan_speed"), QStringList("CPU Fan"));
    }

    void noFanChartExceptOnPi5()
    {
        m_root->write("proc/cpuinfo", "Model\t: Raspberry Pi 4 Model B Rev 1.4\n");
        const auto window = openWindow();
        QVERIFY(window->chart("fan_speed") == nullptr);
        window->refresh();
        QCOMPARE(window->chart("temperature")->samples(0).back(), 45.0);
    }

    void systemSettingsAreMigrated()
    {
        m_root->write("etc-sysmon.ini", "[network]\ndevice_ignore = lo, wlan0\n");
        const auto window = openWindow();
        QVERIFY(QFile::exists(m_root->path("sysmon.ini")));
        QCOMPARE(names(*window, "network_io"), QStringList());
    }

    void reloadAppliesNewSettings()
    {
        const auto window = open("[network]\ndevice_ignore = lo\n");
        window->refresh();
        m_root->write("sysmon.ini", "[network]\ndevice_ignore = wlan0\n");
        window->reload();
        QCoreApplication::processEvents();
        QCOMPARE(names(*window, "network_io"), QStringList({"lo Read", "lo Write"}));
        QTRY_COMPARE(window->findChildren<RollingChart *>().size(), 5); // the old ones are gone
        window->refresh();
        QCOMPARE(window->chart("network_io")->samples(0).size(), std::size_t(1));
        QCOMPARE(menuAction(*window, "&View", "&Disk I/O")->isChecked(), true);
    }

    // --- Samples ---

    void samplesReachTheCharts()
    {
        const auto window = open("");
        window->refresh();
        m_root->setDrive("nvme0n1", 4, 6);
        m_root->setInterface("wlan0", 1000, 2000);
        QTRY_COMPARE((window->refresh(), window->chart("temperature")->samples(2).back()), 39.85);
        QCOMPARE(window->chart("temperature")->samples(0).back(), 45.0);
        QCOMPARE(window->chart("temperature")->samples(1).back(), 0.0); // the SD card
        QCOMPARE(window->chart("fan_speed")->samples(0).back(), 2500.0);
        const auto &disk = *window->chart("disk_io");
        QCOMPARE(*std::max_element(disk.samples(2).begin(), disk.samples(2).end()), 4 * 512.0);
        QCOMPARE(*std::max_element(disk.samples(3).begin(), disk.samples(3).end()), 6 * 512.0);
        const auto &net = window->chart("network_io")->samples(1);
        QCOMPARE(*std::max_element(net.begin(), net.end()), 2000.0);
    }

    void refreshesAndScrollsByItself()
    {
        const auto window = open("", 100);
        m_root->write("proc/stat", fixture("proc/stat.2")); // so the CPU lines aren't flat
        QTRY_VERIFY(window->chart("cpu_utilization")->samples(0).size() >= 5);
        const QImage before = window->grab().toImage();
        QTRY_VERIFY(window->grab().toImage() != before);
    }

    // --- Showing and collapsing ---

    void collapsedChartKeepsCollecting()
    {
        const auto window = open("");
        RollingChart *chart = window->chart("disk_io");
        const int height = window->chart("cpu_utilization")->height();
        QTest::mouseClick(chart, Qt::LeftButton, {}, QPoint(chart->width() / 2, 5));
        QCOMPARE(saved("expanded/disk_io").toBool(), false);
        QTRY_COMPARE(chart->height(), RollingChart::kCollapsedHeight);
        QTRY_VERIFY(window->chart("cpu_utilization")->height() > height); // it gets the space
        window->refresh();
        QCOMPARE(chart->samples(0).size(), std::size_t(1));
        const auto next = openWindow();
        QVERIFY(!next->chart("disk_io")->isExpanded());
    }

    void allCollapsedChartsStayAtTheTop()
    {
        const auto window = open("");
        for (const char *key : {"cpu_utilization", "disk_io", "network_io", "temperature", "fan_speed"}) {
            RollingChart *chart = window->chart(key);
            QTest::mouseClick(chart, Qt::LeftButton, {}, QPoint(chart->width() / 2, 5));
            QCoreApplication::processEvents();
        }
        QTRY_VERIFY(window->chart("temperature")->geometry().bottom() < 150);
        QCOMPARE(window->chart("temperature")->y(), window->chart("fan_speed")->y());
    }

    void hiddenChartStopsCollecting()
    {
        const auto window = open("");
        RollingChart *chart = window->chart("disk_io");
        window->refresh();
        QAction *action = menuAction(*window, "&View", "&Disk I/O");
        action->trigger();
        QVERIFY(!chart->isVisible());
        QCOMPARE(saved("visible/disk_io").toBool(), false);
        window->refresh();
        QCOMPARE(chart->samples(0).size(), std::size_t(1));
        action->trigger();
        QVERIFY(chart->isVisible());
        QVERIFY(chart->samples(0).empty()); // starts afresh
    }

    void stackedPlotsLineUpAndAreTallEnough()
    {
        const auto window = open("");
        window->resize(window->minimumSize());
        QCoreApplication::processEvents();
        const QRect first = window->chart("cpu_utilization")->plotRect();
        for (const char *key : {"disk_io", "network_io"}) {
            QCOMPARE(window->chart(key)->plotRect().left(), first.left());
            QCOMPARE(window->chart(key)->plotRect().right(), first.right());
        }
        for (const char *key : {"cpu_utilization", "disk_io", "network_io", "temperature", "fan_speed"})
            QVERIFY2(window->chart(key)->plotRect().height() >= 100, key);
        QCOMPARE(window->size(), window->minimumSize());
    }

    void oldLayoutIsMigratedOnce()
    {
        m_root->write("settings/oneUpMon/oneUpMon.conf", "[visible]\ndisk_io=false\n[expanded]\ntemperature=false\n");
        {
            const auto window = open("");
            QVERIFY(!window->chart("disk_io")->isVisible());
            QVERIFY(!window->chart("temperature")->isExpanded());
        }
        QVERIFY(QFile::exists(m_root->path("settings/oneUpMon/oneUpMon.conf")));
        QSettings("sysmon", "sysmon").setValue("visible/disk_io", true);
        QVERIFY(openWindow()->chart("disk_io")->isVisible()); // the new file wins
    }

    // --- Problems ---

    void badCaseFanPinIsReported_data()
    {
        QTest::addColumn<QByteArray>("pin");
        for (const char *pin : {"abc", "", "18.5", "-3", "99"})
            QTest::newRow(pin) << QByteArray(pin);
    }
    void badCaseFanPinIsReported()
    {
        QFETCH(QByteArray, pin);
        const auto window = open("[cooling]\ncasefan = " + pin + "\n");
        QCOMPARE(names(*window, "fan_speed"), QStringList("CPU Fan"));
        QTRY_VERIFY(window->warningBox() != nullptr);
        QVERIFY(window->warningBox()->isVisible());
        QVERIFY(window->warningBox()->informativeText().contains("casefan"));
    }

    void unreadableSettingsAreReported()
    {
        const auto window = open("[drive]\ntemp_ignore = sda\ntemp_ignore = sdb\n");
        QTRY_VERIFY(window->warningBox() != nullptr);
        QVERIFY(window->warningBox()->informativeText().contains("already exists"));
    }

    void noWarningsWithoutProblems()
    {
        const auto window = open("");
        QTest::qWait(50);
        QVERIFY(window->warningBox() == nullptr);
        QVERIFY(window->smartctlBox() == nullptr);
    }

    void smartctlFailureIsReportedOnce()
    {
        const FakeSudo sudo("echo 'sudo: a password is required' >&2; exit 1\n");
        m_root->setDrive("sda", 0, 0); // has no kernel sensor
        const auto window = open("");
        window->refresh();
        QTRY_VERIFY(window->smartctlBox() != nullptr);
        const QMessageBox *box = window->smartctlBox();
        QVERIFY(box->informativeText().contains("a password is required"));
        window->refresh();
        QTest::qWait(50);
        QCOMPARE(window->smartctlBox(), box);
        QCOMPARE(sudo.calls().size(), 1);
    }

    // --- Help ---

    void repositoryLink()
    {
        UrlCatcher catcher;
        QDesktopServices::setUrlHandler("https", &catcher, "open");
        const auto window = open("");
        menuAction(*window, "&Help", "&Repository")->trigger();
        QDesktopServices::unsetUrlHandler("https");
        QCOMPARE(catcher.urls, QList<QUrl>{QUrl("https://github.com/JeffCurless/sysmon")});
    }

    void about()
    {
        const auto window = open("");
        const QString text = window->aboutText();
        QVERIFY(text.contains("sysmon " SYSMON_VERSION));
        QVERIFY(text.contains(m_root->path("sysmon.ini")));
        QVERIFY(text.contains("60 seconds of history"));
        QVERIFY(text.contains("MIT License"));
        const QByteArray home = qgetenv("HOME");
        qputenv("HOME", QFileInfo(m_root->path("sysmon.ini")).path().toUtf8());
        QVERIFY(window->aboutText().contains("<tt>~/sysmon.ini</tt>"));
        qputenv("HOME", home);
    }
};

QTEST_MAIN(TestMonitorWindow)
#include "test_monitorwindow.moc"
