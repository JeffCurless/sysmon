// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// INI settings reader.  It never fails: anything missing or unreadable falls
// back to the caller's default, and problems are listed in errors().
//
// The format is the one Python's configparser reads, which earlier versions of
// sysmon used, so existing files keep their meaning.  QSettings can't be used:
// it treats commas and backslashes specially and rewrites files.
//
//   * keys are case-insensitive, section names aren't; "=" or ":" separates
//   * "#" and ";" start a comment only at the beginning of a line
//   * a line indented further than its key continues that key's value
//   * a repeated section or key is an error, and reading stops there
//   * "%%" means "%"; a value with any other "%" is unusable

#pragma once

#include <QMap>
#include <QString>
#include <QStringList>

#include <optional>

class ConfigFile {
public:
    // Reads defaults (INI text) and then the file over it, key by key.  A
    // missing file is not an error.
    explicit ConfigFile(const QString &path, const QString &defaults = {});

    // A value without double quotes and surrounding spaces; nullopt if absent.
    std::optional<QString> value(const QString &section, const QString &key) const;
    // A comma-separated value, without quotes, spaces or empty items.
    QStringList list(const QString &section, const QString &key) const;
    // Every key in a section, with quotes removed from the values.
    QMap<QString, QString> section(const QString &name) const;

    const QStringList &errors() const { return m_errors; }

private:
    void parse(const QString &text, const QString &source);
    void report(const QString &message);

    QMap<QString, QMap<QString, QString>> m_sections;
    QStringList m_errors;
};
