// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

#include "monitorwindow.h"

#include "configfile.h"
#include "drivetemps.h"
#include "rollingchart.h"
#include "settingsdialog.h"
#include "userconfig.h"

#include <QAction>
#include <QDesktopServices>
#include <QDir>
#include <QHBoxLayout>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QShowEvent>
#include <QTextStream>
#include <QUrl>
#include <QWindow>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kMinWidth = 1000;
constexpr int kMinHeight = 800;
constexpr int kMinFrameMs = 33; // scroll at up to about 30 frames a second

const QString kAppName = QStringLiteral("sysmon");
const QString kOldAppName = QStringLiteral("oneUpMon"); // before it was renamed
const QString kRepoUrl = QStringLiteral("https://github.com/JeffCurless/sysmon");

QString shownKey(const QString &chart) { return QStringLiteral("visible/") + chart; }
QString expandedKey(const QString &chart) { return QStringLiteral("expanded/") + chart; }

QStringList readWriteNames(const QStringList &devices)
{
    QStringList names;
    for (const auto &device : devices)
        names << device + QStringLiteral(" Read") << device + QStringLiteral(" Write");
    return names;
}

std::vector<double> flattened(const std::vector<Transfer> &transfers)
{
    std::vector<double> values;
    values.reserve(transfers.size() * 2);
    for (const auto &transfer : transfers) {
        values.push_back(transfer.read);
        values.push_back(transfer.written);
    }
    return values;
}

} // namespace

MonitorWindow::MonitorWindow(const Options &options)
    : m_options(options), m_layoutSettings(kAppName, kAppName)
{
    setWindowTitle(QStringLiteral("System Monitor"));
    setMinimumSize(kMinWidth, kMinHeight);
    migrateOldLayout();
    userconfig::migrate(m_options.configPath, m_options.systemConfigPath);
    createMenus();

    // Precise timers: scrolling relies on samples being a steady second apart,
    // and the default ones may drift by 5%.
    m_refreshTimer.setTimerType(Qt::PreciseTimer);
    m_refreshTimer.setInterval(m_options.refreshMs);
    connect(&m_refreshTimer, &QTimer::timeout, this, &MonitorWindow::refresh);
    m_scrollTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_scrollTimer, &QTimer::timeout, this, &MonitorWindow::scrollCharts);

    reload();
}

MonitorWindow::~MonitorWindow() = default;

// Copies the saved layout from the app's old name the first time it runs.
void MonitorWindow::migrateOldLayout()
{
    if (!m_layoutSettings.allKeys().isEmpty())
        return;
    const QSettings old(kOldAppName, kOldAppName);
    const auto keys = old.allKeys();
    for (const auto &key : keys)
        m_layoutSettings.setValue(key, old.value(key));
    m_layoutSettings.sync();
}

void MonitorWindow::createMenus()
{
    QMenu *file = menuBar()->addMenu(QStringLiteral("&File"));
    file->addAction(QStringLiteral("&Settings…"), QKeySequence(QStringLiteral("Ctrl+,")), this,
                    &MonitorWindow::openSettings);
    file->addSeparator();
    file->addAction(QStringLiteral("&Close"), QKeySequence(QStringLiteral("Ctrl+Q")), this, &QWidget::close);
    m_viewMenu = menuBar()->addMenu(QStringLiteral("&View"));
    QMenu *help = menuBar()->addMenu(QStringLiteral("&Help"));
    help->addAction(QStringLiteral("&Repository"), this, [] { QDesktopServices::openUrl(QUrl(kRepoUrl)); });
    help->addAction(QStringLiteral("&About"), this, &MonitorWindow::showAbout);
}

// --- Building the charts --------------------------------------------------

void MonitorWindow::reload()
{
    m_refreshTimer.stop();
    m_scrollTimer.stop();
    m_charts.clear();
    m_viewMenu->clear();
    m_caseFan.reset(); // releases the GPIO pin, so that it can be claimed again
    m_warnings.clear();

    const ConfigFile config(m_options.configPath, renderSettings(detectDefaults()));
    m_warnings << config.errors(); // already printed
    m_settings = Settings::fromConfig(config);
    openCaseFan(config);

    const QStringList ioDrives = listDrives(m_settings.perfIgnore);
    const QStringList tempDrives = listDrives(m_settings.tempIgnore);
    const QStringList interfaces = listInterfaces(m_settings.deviceIgnore);
    QHash<QString, QString> smartctl;
    const auto entries = config.section(QStringLiteral("smartctl"));
    for (const auto &[drive, setting] : entries.asKeyValueRange())
        smartctl.insert(drive, setting);

    m_cpuLoad.sample(); // the first sample starts here, not at boot
    m_driveIo = std::make_unique<DriveIo>(ioDrives);
    m_network = std::make_unique<NetworkLoad>(interfaces);
    m_driveTemps = std::make_unique<DriveTemps>(tempDrives, smartctl);
    connect(m_driveTemps.get(), &DriveTemps::smartctlUnavailable, this, [this](const QString &reason) {
        m_smartctlBox = openWarningBox(
            QStringLiteral("sysmon drive temperatures"),
            QStringLiteral("Some drive temperatures are turned off: sysmon could not run smartctl."),
            reason
                + QStringLiteral("\n\nDrives without a kernel temperature sensor need passwordless sudo for "
                                 "smartctl (see the README).  Restart sysmon after setting it up."));
    });

    auto *central = new QWidget;
    m_column = new QVBoxLayout(central);
    m_column->setContentsMargins(8, 8, 8, 8);
    m_column->setSpacing(8);
    addChart(QStringLiteral("cpu_utilization"), QStringLiteral("CPU &Utilization"),
             new RollingChart(QStringLiteral("CPU Utilization"), m_cpuLoad.names(), 0, 100), m_column);
    addChart(QStringLiteral("disk_io"), QStringLiteral("&Disk I/O"),
             new RateChart(QStringLiteral("Disk I/O"), readWriteNames(ioDrives)), m_column);
    addChart(QStringLiteral("network_io"), QStringLiteral("&Network I/O"),
             new RateChart(QStringLiteral("Network I/O"), readWriteNames(interfaces)), m_column);
    m_bottomRow = new QHBoxLayout;
    m_bottomRow->setSpacing(8);
    m_column->addLayout(m_bottomRow);
    addChart(QStringLiteral("temperature"), QStringLiteral("&Temperature"),
             new RollingChart(QStringLiteral("Temperature (°C)"), QStringList(QStringLiteral("CPU")) + tempDrives, 20, 80),
             m_bottomRow);
    if (raspberryPiModel() == 5) { // only it reports its fan's speed
        QStringList fans(QStringLiteral("CPU Fan"));
        if (m_caseFan)
            fans << QStringLiteral("Case Fan");
        addChart(QStringLiteral("fan_speed"), QStringLiteral("&Fan Speed"),
                 new RollingChart(QStringLiteral("Fan Speed"), fans, 0, 6000), m_bottomRow);
    }
    m_column->addStretch();
    shareLegendWidth();
    updateStretch();
    setCentralWidget(central); // deletes the old one, with its charts

    m_sinceRefresh.start();
    m_refreshTimer.start();
    if (isVisible())
        showWarnings();
}

void MonitorWindow::openCaseFan(const ConfigFile &config)
{
    const auto setting = config.value(QStringLiteral("cooling"), QStringLiteral("casefan"));
    if (!setting)
        return;
    const QString prefix = QStringLiteral("Ignoring [cooling] casefan = %1: ").arg(*setting);
    if (!m_settings.caseFan) {
        warn(prefix + QStringLiteral("not a BCM GPIO pin number (0-%1)").arg(kMaxBcmPin));
        return;
    }
    QString error;
    m_caseFan = CaseFan::open(*m_settings.caseFan, error);
    if (!m_caseFan)
        warn(prefix + QStringLiteral("could not set up GPIO: ") + error);
}

void MonitorWindow::addChart(const QString &key, const QString &menuText, RollingChart *chart, QBoxLayout *layout)
{
    layout->addWidget(chart);
    m_charts.push_back({key, chart});
    chart->setExpanded(m_layoutSettings.value(expandedKey(key), true).toBool());
    const bool shown = m_layoutSettings.value(shownKey(key), true).toBool();
    chart->setVisible(shown);
    connect(chart, &RollingChart::toggled, this, [this, key](bool expanded) {
        m_layoutSettings.setValue(expandedKey(key), expanded);
        updateStretch();
    });

    QAction *action = m_viewMenu->addAction(menuText);
    action->setCheckable(true);
    action->setChecked(shown);
    connect(action, &QAction::triggered, chart, [this, key, chart](bool show) {
        m_layoutSettings.setValue(shownKey(key), show);
        if (show) { // it wasn't collecting, so start afresh
            chart->clear();
            chart->setExpanded(true);
            m_layoutSettings.setValue(expandedKey(key), true);
        }
        chart->setVisible(show);
        updateStretch();
    });
}

// Gives every legend the width of the widest, so the stacked plots line up.
void MonitorWindow::shareLegendWidth()
{
    int widest = 0;
    for (const auto &entry : m_charts)
        widest = std::max(widest, entry.chart->legendWidth());
    for (const auto &entry : m_charts) {
        // The fan chart isn't stacked, so without a legend it can use the space.
        const bool unused = entry.key == QLatin1String("fan_speed") && entry.chart->legendWidth() == 0;
        entry.chart->setLegendWidth(unused ? 0 : widest);
    }
}

// Shares the height between the rows with an expanded chart.  With none, the
// spacer at the bottom takes it, so the collapsed bars stay together at the top.
void MonitorWindow::updateStretch()
{
    const auto isOpen = [](const QLayoutItem *item) {
        const auto *chart = qobject_cast<const RollingChart *>(item->widget());
        return chart != nullptr && !chart->isHidden() && chart->isExpanded();
    };
    bool anyOpen = false;
    const int spacer = m_column->count() - 1;
    for (int i = 0; i < spacer; ++i) {
        bool open = isOpen(m_column->itemAt(i));
        if (m_column->itemAt(i)->layout() == m_bottomRow) {
            for (int j = 0; j < m_bottomRow->count(); ++j) {
                const bool chartOpen = isOpen(m_bottomRow->itemAt(j));
                // a collapsed bar next to an open chart sits at the top
                m_bottomRow->setAlignment(m_bottomRow->itemAt(j)->widget(),
                                          chartOpen ? Qt::Alignment() : Qt::Alignment(Qt::AlignTop));
                open = open || chartOpen;
            }
        }
        m_column->setStretch(i, open ? 1 : 0);
        anyOpen = anyOpen || open;
    }
    m_column->setStretch(spacer, anyOpen ? 0 : 1);
}

RollingChart *MonitorWindow::chart(const QString &key) const
{
    const auto found =
        std::find_if(m_charts.begin(), m_charts.end(), [&](const Entry &entry) { return entry.key == key; });
    return found == m_charts.end() ? nullptr : found->chart;
}

// --- Refreshing and scrolling ---------------------------------------------

void MonitorWindow::refresh()
{
    // A chart that is turned off doesn't collect; a collapsed one does.
    const auto add = [this](const char *key, const std::vector<double> &values) {
        RollingChart *target = chart(QLatin1String(key));
        if (target != nullptr && target->isVisible())
            target->append(values);
    };
    add("cpu_utilization", m_cpuLoad.sample());
    add("disk_io", flattened(m_driveIo->sample()));
    add("network_io", flattened(m_network->sample()));

    if (chart(QStringLiteral("temperature"))->isVisible()) {
        std::vector<double> temperatures{cpuTemperature().value_or(0)};
        const auto drives = m_driveTemps->temperatures();
        temperatures.insert(temperatures.end(), drives.begin(), drives.end());
        add("temperature", temperatures);
        m_driveTemps->poll(); // for the next refresh
    }

    std::vector<double> fans{cpuFanSpeed()};
    if (m_caseFan)
        fans.push_back(m_caseFan->rpm());
    add("fan_speed", fans);

    m_sinceRefresh.start(); // the charts now trail these samples
    scheduleScrolling();
}

// Runs the scroll timer just fast enough to catch each one-pixel step of the
// chart that moves fastest, and not at all if nothing on the screen moves.
void MonitorWindow::scheduleScrolling()
{
    double distance = 0;
    if (windowHandle() != nullptr && windowHandle()->isExposed() && !isMinimized()) {
        for (const auto &entry : m_charts)
            distance = std::max(distance, entry.chart->scrollDistance());
    }
    if (distance <= 0) {
        m_scrollTimer.stop();
        return;
    }
    m_scrollTimer.start(std::max(kMinFrameMs, static_cast<int>(std::ceil(m_options.refreshMs / distance))));
}

void MonitorWindow::scrollCharts()
{
    const double fraction = static_cast<double>(m_sinceRefresh.elapsed()) / m_options.refreshMs;
    for (const auto &entry : m_charts)
        entry.chart->scrollTo(fraction);
}

// --- Dialogs --------------------------------------------------------------

void MonitorWindow::openSettings()
{
    SettingsDialog dialog(m_settings, listDrives(), listInterfaces(), detectDefaults, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    QString error;
    if (!userconfig::save(m_options.configPath, renderSettings(dialog.settings()), error)) {
        QMessageBox::warning(this, QStringLiteral("Settings not saved"),
                             QStringLiteral("Could not write %1: %2").arg(m_options.configPath, error));
        return;
    }
    reload();
}

QString MonitorWindow::aboutText() const
{
    QString file = m_options.configPath;
    if (const QString home = QDir::homePath() + QLatin1Char('/'); file.startsWith(home))
        file.replace(0, home.size(), QStringLiteral("~/"));
    return QStringLiteral("<h3>sysmon %1</h3>"
                          "<p>A system monitor for Raspberry Pi based systems.</p>"
                          "<p>Live charts of CPU utilization, disk and network I/O, temperatures and fan "
                          "speed, with %2 seconds of history.</p>"
                          "<p>Settings: <b>File → Settings</b><br><tt>%3</tt></p>"
                          "<p>Copyright © 2026 Jeff Curless<br>MIT License<br>%4</p>")
        .arg(QStringLiteral(SYSMON_VERSION).toHtmlEscaped(),
             QString::number(RollingChart::kWindow * m_options.refreshMs / 1000), file.toHtmlEscaped(), kRepoUrl);
}

void MonitorWindow::showAbout()
{
    QMessageBox::about(this, QStringLiteral("About sysmon"), aboutText());
}

// Prints a setup problem, and keeps it for the message box: sysmon started
// from the menu has no terminal.
void MonitorWindow::warn(const QString &message)
{
    QTextStream(stdout) << message << "\n";
    m_warnings << message;
}

void MonitorWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    if (!event->spontaneous())
        QTimer::singleShot(0, this, &MonitorWindow::showWarnings);
}

void MonitorWindow::showWarnings()
{
    if (m_warnings.isEmpty())
        return;
    m_warningBox = openWarningBox(QStringLiteral("sysmon settings"),
                                  QStringLiteral("Some sysmon settings could not be used."),
                                  m_warnings.join(QStringLiteral("\n\n"))
                                      + QStringLiteral("\n\nChange them with File → Settings."));
    m_warnings.clear();
}

QMessageBox *MonitorWindow::openWarningBox(const QString &title, const QString &summary, const QString &details)
{
    auto *box = new QMessageBox(QMessageBox::Warning, title, summary, QMessageBox::Ok, this);
    box->setInformativeText(details);
    box->open(); // doesn't block
    return box;
}
