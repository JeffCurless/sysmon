// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

#include "settingsdialog.h"

#include "drivetemps.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace {

const QString kAuto = QStringLiteral("(auto)");
const QString kErrorStyle = QStringLiteral("color: #ff8080;");

// The smartctl type chosen in a combo box, or "" for automatic.
QString chosenType(const QComboBox *combo)
{
    const QString text = combo->currentText().trimmed();
    return text == kAuto ? QString() : text;
}

// Devices to hide: the unchecked ones, and hidden ones that aren't present now.
QStringList hiddenDevices(const QStringList &present, const QMap<QString, QCheckBox *> &boxes,
                          const QStringList &loaded)
{
    QStringList hidden;
    for (const auto &name : present) {
        if (!boxes[name]->isChecked())
            hidden << name;
    }
    for (const auto &name : loaded) {
        if (!present.contains(name))
            hidden << name;
    }
    return hidden;
}

} // namespace

SettingsDialog::SettingsDialog(const Settings &settings, const QStringList &drives, const QStringList &interfaces,
                               std::function<Settings()> defaults, QWidget *parent)
    : QDialog(parent), m_drives(drives), m_interfaces(interfaces), m_defaults(std::move(defaults))
{
    setWindowTitle(QStringLiteral("sysmon Settings"));
    auto *layout = new QVBoxLayout(this);

    auto *driveGroup = new QGroupBox(QStringLiteral("Drives"));
    auto *grid = new QGridLayout(driveGroup);
    int column = 0;
    for (const char *heading : {"Drive", "Temperature", "Disk I/O", "smartctl type"})
        grid->addWidget(new QLabel(QStringLiteral("<b>%1</b>").arg(QLatin1String(heading))), 0, column++);
    int row = 1;
    for (const auto &drive : drives) {
        auto *temp = new QCheckBox(QStringLiteral("show"));
        temp->setObjectName(QStringLiteral("temp:") + drive);
        auto *perf = new QCheckBox(QStringLiteral("show"));
        perf->setObjectName(QStringLiteral("perf:") + drive);
        auto *type = new QComboBox;
        type->setObjectName(QStringLiteral("smartctl:") + drive);
        type->setEditable(true);
        type->addItem(kAuto);
        for (const char *name : {"sat", "nvme", "usbjmicron", "usbcypress", "usbprolific", "usbsunplus", "scsi"})
            type->addItem(QLatin1String(name));
        type->setToolTip(QStringLiteral(
            "Device type passed to smartctl as '-d TYPE', e.g. sat for a USB-SATA bridge.  Leave as (auto) "
            "unless the drive's temperature reads 0.  Not used for drives with a kernel temperature sensor."));
        connect(type, &QComboBox::currentTextChanged, this, &SettingsDialog::validate);
        grid->addWidget(new QLabel(drive), row, 0);
        grid->addWidget(temp, row, 1);
        grid->addWidget(perf, row, 2);
        grid->addWidget(type, row, 3);
        m_tempBoxes[drive] = temp;
        m_perfBoxes[drive] = perf;
        m_smartctlTypes[drive] = type;
        ++row;
    }
    if (drives.isEmpty())
        grid->addWidget(new QLabel(QStringLiteral("No drives found.")), 1, 0, 1, 4);
    layout->addWidget(driveGroup);

    auto *networkGroup = new QGroupBox(QStringLiteral("Network I/O: interfaces to show"));
    auto *networkRow = new QHBoxLayout(networkGroup);
    for (const auto &name : interfaces) {
        auto *box = new QCheckBox(name);
        box->setObjectName(QStringLiteral("net:") + name);
        networkRow->addWidget(box);
        m_interfaceBoxes[name] = box;
    }
    if (interfaces.isEmpty())
        networkRow->addWidget(new QLabel(QStringLiteral("No network interfaces found.")));
    networkRow->addStretch(1);
    layout->addWidget(networkGroup);

    auto *fanGroup = new QGroupBox(QStringLiteral("Case fan (Raspberry Pi 5 / CM5 only)"));
    auto *fanRow = new QHBoxLayout(fanGroup);
    m_fanBox = new QCheckBox(QStringLiteral("Tachometer on GPIO pin (BCM)"));
    m_fanBox->setObjectName(QStringLiteral("fan"));
    m_fanPin = new QSpinBox;
    m_fanPin->setObjectName(QStringLiteral("fanPin"));
    m_fanPin->setRange(0, kMaxBcmPin);
    connect(m_fanBox, &QCheckBox::toggled, m_fanPin, &QWidget::setEnabled);
    fanRow->addWidget(m_fanBox);
    fanRow->addWidget(m_fanPin);
    fanRow->addStretch(1);
    layout->addWidget(fanGroup);

    m_status = new QLabel;
    m_status->setObjectName(QStringLiteral("status"));
    m_status->setStyleSheet(kErrorStyle);
    layout->addWidget(m_status);

    auto *buttons =
        new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults);
    m_save = buttons->button(QDialogButtonBox::Save);
    m_save->setObjectName(QStringLiteral("save"));
    QPushButton *reset = buttons->button(QDialogButtonBox::RestoreDefaults);
    reset->setObjectName(QStringLiteral("reset"));
    reset->setText(QStringLiteral("Reset to defaults"));
    connect(reset, &QPushButton::clicked, this, [this] { load(m_defaults()); });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    load(settings);
}

void SettingsDialog::load(const Settings &settings)
{
    m_loaded = settings;
    for (const auto &drive : std::as_const(m_drives)) {
        m_tempBoxes[drive]->setChecked(!settings.tempIgnore.contains(drive));
        m_perfBoxes[drive]->setChecked(!settings.perfIgnore.contains(drive));
        m_smartctlTypes[drive]->setCurrentText(settings.smartctl.value(drive, kAuto));
    }
    for (const auto &name : std::as_const(m_interfaces))
        m_interfaceBoxes[name]->setChecked(!settings.deviceIgnore.contains(name));
    m_fanBox->setChecked(settings.caseFan.has_value());
    m_fanPin->setEnabled(settings.caseFan.has_value());
    m_fanPin->setValue(settings.caseFan.value_or(0));
    validate();
}

// Allows saving only while every smartctl type is valid.
void SettingsDialog::validate()
{
    QStringList bad;
    for (const auto &[drive, combo] : m_smartctlTypes.asKeyValueRange()) {
        const QString type = chosenType(combo);
        const bool valid = type.isEmpty() || smartctlDeviceType(QStringLiteral("-d ") + type).has_value();
        combo->setStyleSheet(valid ? QString() : kErrorStyle);
        if (!valid)
            bad << drive;
    }
    m_status->setText(bad.isEmpty() ? QString()
                                    : QStringLiteral("Invalid smartctl type for ") + bad.join(QStringLiteral(", ")));
    m_save->setEnabled(bad.isEmpty());
}

Settings SettingsDialog::settings() const
{
    Settings result;
    result.tempIgnore = hiddenDevices(m_drives, m_tempBoxes, m_loaded.tempIgnore);
    result.perfIgnore = hiddenDevices(m_drives, m_perfBoxes, m_loaded.perfIgnore);
    result.deviceIgnore = hiddenDevices(m_interfaces, m_interfaceBoxes, m_loaded.deviceIgnore);
    if (m_fanBox->isChecked())
        result.caseFan = m_fanPin->value();
    result.smartctl = m_loaded.smartctl;
    for (const auto &[drive, combo] : m_smartctlTypes.asKeyValueRange()) {
        if (const QString type = chosenType(combo); type.isEmpty())
            result.smartctl.remove(drive);
        else
            result.smartctl[drive] = type;
    }
    result.reasons = m_loaded.reasons;
    return result;
}
