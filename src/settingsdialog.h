// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// The File -> Settings dialog.
//
// It can only produce valid settings: devices are checkboxes, the fan pin is
// limited to the header's, and Save is disabled while a smartctl type isn't
// valid.  Settings for devices that aren't present (an unplugged USB drive,
// say) are kept.

#pragma once

#include "autoconfig.h"

#include <QDialog>
#include <QMap>

#include <functional>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;

class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    // drives and interfaces: everything present now, whether hidden or not.
    // defaults: called by "Reset to defaults".
    SettingsDialog(const Settings &settings, const QStringList &drives, const QStringList &interfaces,
                   std::function<Settings()> defaults, QWidget *parent = nullptr);

    // The settings as shown in the form.
    Settings settings() const;

private:
    void load(const Settings &settings);
    void validate();

    QStringList m_drives;
    QStringList m_interfaces;
    std::function<Settings()> m_defaults;
    Settings m_loaded;

    // Each has an object name, e.g. "temp:sda", for the tests.
    QMap<QString, QCheckBox *> m_tempBoxes;
    QMap<QString, QCheckBox *> m_perfBoxes;
    QMap<QString, QCheckBox *> m_interfaceBoxes;
    QMap<QString, QComboBox *> m_smartctlTypes;
    QCheckBox *m_fanBox;
    QSpinBox *m_fanPin;
    QLabel *m_status;
    QPushButton *m_save;
};
