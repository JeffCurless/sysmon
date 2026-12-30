// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// sysmon: a system monitor for Raspberry Pi based systems.

#include "autoconfig.h"
#include "monitorwindow.h"
#include "userconfig.h"

#include <QApplication>
#include <QIcon>
#include <QPalette>
#include <QTextStream>

#include <string_view>

namespace {

void applyDarkPalette()
{
    const QColor dark(30, 30, 30);
    const QColor mid(45, 45, 45);
    const QColor light(220, 220, 220);
    const QColor accent(85, 153, 221);
    QPalette palette;
    palette.setColor(QPalette::Window, dark);
    palette.setColor(QPalette::WindowText, light);
    palette.setColor(QPalette::Base, QColor(39, 39, 39));
    palette.setColor(QPalette::AlternateBase, mid);
    palette.setColor(QPalette::ToolTipBase, QColor(255, 255, 220));
    palette.setColor(QPalette::ToolTipText, Qt::black);
    palette.setColor(QPalette::Text, light);
    palette.setColor(QPalette::Button, mid);
    palette.setColor(QPalette::ButtonText, light);
    palette.setColor(QPalette::BrightText, QColor(255, 80, 80));
    palette.setColor(QPalette::Link, accent);
    palette.setColor(QPalette::Highlight, accent);
    palette.setColor(QPalette::HighlightedText, dark);
    QApplication::setPalette(palette);
}

QIcon appIcon()
{
    QIcon icon;
    for (const int size : {16, 22, 24, 32, 48, 64, 128, 256})
        icon.addFile(QStringLiteral(":/icons/sysmon%1x%1.png").arg(size));
    return icon;
}

constexpr const char *kUsage = "Usage: sysmon [--print-defaults | --version | --help]\n\n"
                               "Shows live charts of CPU, disk, network, temperature and fan activity.\n\n"
                               "  --print-defaults  print this machine's default settings and exit\n"
                               "  --version         print the version and exit\n"
                               "  --help            print this text and exit\n";

} // namespace

int main(int argc, char *argv[])
{
    // These work without a display.  Anything else is left for Qt, which has
    // options of its own.
    QTextStream out(stdout);
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument = argv[i];
        if (argument == "--print-defaults")
            out << renderSettings(detectDefaults());
        else if (argument == "--version")
            out << "sysmon " << SYSMON_VERSION << "\n";
        else if (argument == "--help" || argument == "-h")
            out << kUsage;
        else
            continue;
        return 0;
    }

    // Keep the desktop's Qt theme (e.g. qt6ct) from overriding the dark palette.
    qputenv("QT_QPA_PLATFORMTHEME", "fusion");
    const QApplication app(argc, argv);
    QApplication::setDesktopFileName(QStringLiteral("sysmon")); // finds the icon under Wayland
    QApplication::setWindowIcon(appIcon());
    applyDarkPalette();

    MonitorWindow window({.configPath = userconfig::path(),
                          .systemConfigPath = QString::fromLatin1(userconfig::kSystemConfig)});
    window.show();
    return QApplication::exec();
}
