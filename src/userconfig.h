// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// Where the user's settings file lives, and how it is saved.
//
// Settings are per user, not in /etc: sysmon reaches root only through
// `sudo smartctl`, so sudo is the security boundary and a personal file can't
// grant anything new.  A shared writable file would let one user choose the
// options another user's smartctl runs with as root.

#pragma once

#include <QString>

namespace userconfig {

// Used by old versions; read once, to seed a missing personal file.
inline constexpr const char *kSystemConfig = "/etc/sysmon.ini";

// $XDG_CONFIG_HOME/sysmon/sysmon.ini, normally ~/.config/sysmon/sysmon.ini.
QString path();

// Copies systemPath to userPath if there is no userPath yet; true if it did.
bool migrate(const QString &userPath, const QString &systemPath);

// Atomically replaces a file, creating its directory if needed.  On failure
// the old file is untouched and error says what went wrong.
bool save(const QString &path, const QString &text, QString &error);

} // namespace userconfig
