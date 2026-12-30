// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// The main window: the charts, the menus and the refresh timer.

#pragma once

#include "autoconfig.h"
#include "fanspeed.h"
#include "systemsupport.h"

#include <QElapsedTimer>
#include <QMainWindow>
#include <QSettings>
#include <QTimer>

#include <memory>
#include <vector>

class ConfigFile;
class DriveTemps;
class QBoxLayout;
class QMenu;
class QMessageBox;
class RollingChart;

class MonitorWindow : public QMainWindow {
    Q_OBJECT

public:
    struct Options {
        QString configPath;       // this user's settings file
        QString systemConfigPath; // the old shared one, copied to configPath once
        int refreshMs = 1000;
    };
    explicit MonitorWindow(const Options &options);
    ~MonitorWindow() override;
    MonitorWindow(const MonitorWindow &) = delete;
    MonitorWindow &operator=(const MonitorWindow &) = delete;

    // Reads every data source and adds the samples to the charts.
    void refresh();
    // Reads the settings file again and rebuilds the charts from it.  Their
    // history restarts; which are shown or collapsed is kept.
    void reload();

    // A chart by its key: cpu_utilization, disk_io, network_io, temperature or
    // fan_speed.  Null if this machine doesn't have it.
    RollingChart *chart(const QString &key) const;
    QString aboutText() const;
    QMessageBox *warningBox() const { return m_warningBox; }
    QMessageBox *smartctlBox() const { return m_smartctlBox; }

protected:
    void showEvent(QShowEvent *event) override;

private:
    struct Entry {
        QString key; // for saving whether it is shown and expanded
        RollingChart *chart;
    };

    void migrateOldLayout();
    void createMenus();
    void openCaseFan(const ConfigFile &config);
    void addChart(const QString &key, const QString &menuText, RollingChart *chart, QBoxLayout *layout);
    void shareLegendWidth();
    void updateStretch();
    void scrollCharts();
    void scheduleScrolling();
    void openSettings();
    void showAbout();
    void warn(const QString &message);
    void showWarnings();
    QMessageBox *openWarningBox(const QString &title, const QString &summary, const QString &details);

    Options m_options;
    QSettings m_layoutSettings;
    Settings m_settings; // as loaded, for the Settings dialog
    QStringList m_warnings; // problems to show once the window is up
    QMessageBox *m_warningBox = nullptr;
    QMessageBox *m_smartctlBox = nullptr;

    CpuLoad m_cpuLoad;
    std::unique_ptr<DriveIo> m_driveIo;
    std::unique_ptr<NetworkLoad> m_network;
    std::unique_ptr<DriveTemps> m_driveTemps;
    std::unique_ptr<CaseFan> m_caseFan;

    QMenu *m_viewMenu = nullptr;
    std::vector<Entry> m_charts;
    QBoxLayout *m_column = nullptr;    // the rows of charts, then a spacer
    QBoxLayout *m_bottomRow = nullptr; // temperature and fan speed, side by side

    QTimer m_refreshTimer;
    QTimer m_scrollTimer;
    QElapsedTimer m_sinceRefresh;
};
