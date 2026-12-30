// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// Tests for the File -> Settings dialog.

#include "settingsdialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QtTest>

class TestSettingsDialog : public QObject {
    Q_OBJECT

    static SettingsDialog *open(QObject *owner, const Settings &settings)
    {
        auto *dialog = new SettingsDialog(settings, {"mmcblk0", "nvme0n1"}, {"eth0", "lo", "wlan0"}, [] {
            return Settings{.deviceIgnore = {"lo"}, .reasons = {"test"}};
        });
        connect(owner, &QObject::destroyed, dialog, &QObject::deleteLater);
        return dialog;
    }
    static QCheckBox *box(const SettingsDialog *dialog, const QString &name)
    {
        return dialog->findChild<QCheckBox *>(name);
    }

private slots:
    void showsSettings()
    {
        QObject owner;
        const auto *dialog = open(&owner, {.tempIgnore = {"mmcblk0"}, .deviceIgnore = {"lo"}, .caseFan = 18,
                                           .smartctl = {{"nvme0n1", "nvme"}}});
        QVERIFY(!box(dialog, "temp:mmcblk0")->isChecked());
        QVERIFY(box(dialog, "perf:mmcblk0")->isChecked());
        QVERIFY(box(dialog, "temp:nvme0n1")->isChecked());
        QVERIFY(!box(dialog, "net:lo")->isChecked());
        QVERIFY(box(dialog, "net:eth0")->isChecked());
        QVERIFY(box(dialog, "fan")->isChecked());
        QCOMPARE(dialog->findChild<QSpinBox *>("fanPin")->value(), 18);
        QCOMPARE(dialog->findChild<QComboBox *>("smartctl:nvme0n1")->currentText(), QString("nvme"));
        QCOMPARE(dialog->findChild<QComboBox *>("smartctl:mmcblk0")->currentText(), QString("(auto)"));
    }

    void unchangedFormReturnsTheSameSettings()
    {
        QObject owner;
        const Settings settings{.tempIgnore = {"mmcblk0", "sda"}, // sda isn't plugged in now
                                .perfIgnore = {"mmcblk0", "sda"},
                                .deviceIgnore = {"eth0", "lo", "usb0"},
                                .caseFan = 4,
                                .smartctl = {{"nvme0n1", "sat"}, {"sda", "sat"}}};
        QCOMPARE(open(&owner, settings)->settings(), settings);
    }

    void edits()
    {
        QObject owner;
        const auto *dialog = open(&owner, {.tempIgnore = {"mmcblk0"}, .perfIgnore = {"mmcblk0"},
                                           .deviceIgnore = {"eth0", "lo"}, .smartctl = {{"mmcblk0", "scsi"}}});
        QVERIFY(!dialog->findChild<QSpinBox *>("fanPin")->isEnabled());
        box(dialog, "net:eth0")->setChecked(true);
        box(dialog, "net:wlan0")->setChecked(false);
        box(dialog, "perf:mmcblk0")->setChecked(true);
        box(dialog, "fan")->setChecked(true);
        dialog->findChild<QSpinBox *>("fanPin")->setValue(18);
        dialog->findChild<QComboBox *>("smartctl:nvme0n1")->setCurrentText("sat");
        dialog->findChild<QComboBox *>("smartctl:mmcblk0")->setCurrentText("(auto)");
        QCOMPARE(dialog->settings(), (Settings{.tempIgnore = {"mmcblk0"}, .deviceIgnore = {"lo", "wlan0"},
                                               .caseFan = 18, .smartctl = {{"nvme0n1", "sat"}}}));
    }

    void invalidSmartctlTypeDisablesSave()
    {
        QObject owner;
        const auto *dialog = open(&owner, {});
        const auto *save = dialog->findChild<QPushButton *>("save");
        auto *type = dialog->findChild<QComboBox *>("smartctl:nvme0n1");
        QVERIFY(save->isEnabled());
        type->setCurrentText("sat -t long");
        QVERIFY(!save->isEnabled());
        QVERIFY(dialog->findChild<QLabel *>("status")->text().contains("nvme0n1"));
        type->setCurrentText("sat,12");
        QVERIFY(save->isEnabled());
    }

    void resetToDefaults()
    {
        QObject owner;
        const auto *dialog = open(&owner, {.tempIgnore = {"mmcblk0"}, .deviceIgnore = {"eth0"}, .caseFan = 4});
        dialog->findChild<QPushButton *>("reset")->click();
        QCOMPARE(dialog->settings(), (Settings{.deviceIgnore = {"lo"}, .reasons = {"test"}}));
    }
};

QTEST_MAIN(TestSettingsDialog)
#include "test_settingsdialog.moc"
