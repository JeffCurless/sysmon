// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

#include "configfile.h"

#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QStringDecoder>
#include <QTextStream>

namespace {

QString withoutQuotes(QString text)
{
    return text.remove(QLatin1Char('"')).trimmed();
}

// Undoes "%%"; nullopt if there is any other "%".
std::optional<QString> unescapePercent(QString text)
{
    QString rest = text;
    if (rest.remove(QLatin1String("%%")).contains(QLatin1Char('%')))
        return std::nullopt;
    return text.replace(QLatin1String("%%"), QLatin1String("%"));
}

} // namespace

ConfigFile::ConfigFile(const QString &path, const QString &defaults)
{
    parse(defaults, QStringLiteral("built-in defaults"));
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return;
    QStringDecoder decode(QStringDecoder::Utf8);
    const QString text = decode(file.readAll());
    if (decode.hasError())
        report(QStringLiteral("Problem reading %1: it is not UTF-8 text").arg(path));
    else
        parse(text, path);
}

void ConfigFile::report(const QString &message)
{
    QTextStream(stdout) << message << "\n";
    m_errors << message;
}

void ConfigFile::parse(const QString &text, const QString &source)
{
    static const QRegularExpression sectionPattern(QStringLiteral(R"(\A\[(.+)\])"));
    static const QRegularExpression optionPattern(QStringLiteral(R"(\A(.*?)\s*[=:]\s*(.*)\z)"));

    QSet<QString> seenSections;
    QSet<QString> seenKeys; // in the current section
    QString section;
    QString key; // the option a more-indented line would continue
    qsizetype keyIndent = 0;
    int lineNumber = 0;

    const auto problem = [&](const QString &what) {
        report(QStringLiteral("Problem reading %1: line %2: %3").arg(source).arg(lineNumber).arg(what));
    };

    const auto lines = QStringView(text).split(QLatin1Char('\n'));
    for (const QStringView raw : lines) {
        ++lineNumber;
        const QString line = raw.trimmed().toString();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')) || line.startsWith(QLatin1Char(';')))
            continue;
        qsizetype indent = 0;
        while (raw[indent].isSpace())
            ++indent;

        if (!key.isEmpty() && indent > keyIndent) {
            m_sections[section][key] += QLatin1Char('\n') + line;
            continue;
        }
        keyIndent = indent;

        if (const auto header = sectionPattern.match(line); header.hasMatch()) {
            section = header.captured(1);
            key.clear();
            seenKeys.clear();
            if (seenSections.contains(section)) {
                problem(QStringLiteral("section '%1' already exists").arg(section));
                return;
            }
            seenSections.insert(section);
            m_sections[section]; // exists even if empty
            continue;
        }
        if (section.isEmpty()) {
            problem(QStringLiteral("no [section] before '%1'").arg(line));
            return;
        }
        const auto option = optionPattern.match(line);
        if (!option.hasMatch() || option.captured(1).isEmpty()) {
            problem(QStringLiteral("'%1' is not 'key = value'").arg(line));
            if (option.hasMatch())
                key.clear(); // no name: an indented line after it continues nothing
            continue;
        }
        key = option.captured(1).toLower();
        if (seenKeys.contains(key)) {
            problem(QStringLiteral("'%1' in section '%2' already exists").arg(key, section));
            return;
        }
        seenKeys.insert(key);
        m_sections[section][key] = option.captured(2);
    }
}

std::optional<QString> ConfigFile::value(const QString &section, const QString &key) const
{
    const auto options = m_sections.constFind(section);
    if (options == m_sections.constEnd())
        return std::nullopt;
    const auto found = options->constFind(key.toLower());
    if (found == options->constEnd())
        return std::nullopt;
    const auto text = unescapePercent(*found);
    return text ? std::optional(withoutQuotes(*text)) : std::nullopt;
}

QStringList ConfigFile::list(const QString &section, const QString &key) const
{
    QStringList items;
    const auto parts = value(section, key).value_or(QString()).split(QLatin1Char(','));
    for (const auto &part : parts) {
        if (const QString item = part.trimmed(); !item.isEmpty())
            items << item;
    }
    return items;
}

QMap<QString, QString> ConfigFile::section(const QString &name) const
{
    auto options = m_sections.value(name);
    for (auto &text : options)
        text = withoutQuotes(text);
    return options;
}
