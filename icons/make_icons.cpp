// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// Renders the PNG icon set from sysmonicon.svg, for desktops that prefer
// ready-made sizes to scaling the SVG.  Run it after changing the SVG, and
// commit the results:
//
//     cmake --build build --target icons
//
// Usage: make_icons DIRECTORY SIZE...
// It uses Qt's SVG image plugin (Debian package qt6-svg-plugins).

#include <QGuiApplication>
#include <QImageReader>
#include <QTextStream>

int main(int argc, char *argv[])
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    const QGuiApplication app(argc, argv);
    QTextStream out(stdout);
    const QStringList arguments = QGuiApplication::arguments();
    const QString directory = arguments.value(1);
    for (const auto &argument : arguments.mid(2)) {
        const int size = argument.toInt();
        QImageReader reader(directory + QStringLiteral("/sysmonicon.svg"));
        reader.setScaledSize(QSize(size, size));
        const QImage image = reader.read();
        const QString name = QStringLiteral("sysmon%1x%1.png").arg(size);
        if (image.isNull() || !image.save(directory + QLatin1Char('/') + name)) {
            out << "cannot write " << name << ": " << reader.errorString() << "\n";
            return 1;
        }
        out << "wrote " << name << "\n";
    }
    return 0;
}
