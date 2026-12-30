// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

#include "fanspeed.h"

#include "systemsupport.h"

#include <array>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <string_view>

#include <fcntl.h>
#include <linux/gpio.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace {

// Plenty for the second between refreshes: 6000 RPM is 200 pulses.  If it does
// overflow, the kernel drops the oldest.
constexpr unsigned kEventBuffer = 1024;

QString lastError()
{
    return QString::fromStdString(std::generic_category().message(errno));
}

// Opens the GPIO chip behind the 40-pin header, or returns -1 and sets error.
int openHeaderChip(QString &error)
{
    error = QStringLiteral("no Raspberry Pi GPIO header found");
    for (const auto &name : listDirectory("/dev")) {
        if (!name.starts_with("gpiochip"))
            continue;
        const int fd = ::open(("/dev/" + name).c_str(), O_RDWR | O_CLOEXEC);
        if (fd < 0) {
            error = QStringLiteral("/dev/%1: %2").arg(QString::fromStdString(name), lastError());
            continue;
        }
        gpiochip_info info{};
        if (::ioctl(fd, GPIO_GET_CHIPINFO_IOCTL, &info) == 0) {
            const std::string_view label = info.label;
            // Pi 5; Pi 4; older models
            if (label == "pinctrl-rp1" || label == "pinctrl-bcm2711" || label == "pinctrl-bcm2835") {
                error.clear();
                return fd;
            }
        }
        ::close(fd);
    }
    return -1;
}

} // namespace

void Tachometer::addPulse(std::int64_t timeNs)
{
    if (m_last) {
        const std::int64_t interval = timeNs - *m_last;
        if (interval < kMinPulseNs)
            return;
        if (interval <= kStoppedNs) { // a longer gap means the fan was stopped
            ++m_intervals;
            m_span += interval;
        }
    }
    m_last = timeNs;
}

double Tachometer::rpm(std::int64_t nowNs)
{
    if (m_intervals > 0)
        m_rpm = m_intervals / kPulsesPerTurn * 60e9 / static_cast<double>(m_span);
    m_intervals = 0;
    m_span = 0;
    if (!m_last || nowNs - *m_last > kStoppedNs)
        m_rpm = 0;
    return m_rpm;
}

std::unique_ptr<CaseFan> CaseFan::open(int pin, QString &error)
{
    const int chip = openHeaderChip(error);
    if (chip < 0)
        return nullptr;
    gpio_v2_line_request request{};
    request.offsets[0] = static_cast<__u32>(pin);
    request.num_lines = 1;
    request.event_buffer_size = kEventBuffer;
    request.config.flags =
        GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_EDGE_FALLING | GPIO_V2_LINE_FLAG_BIAS_PULL_UP;
    std::strncpy(request.consumer, "sysmon", sizeof(request.consumer) - 1);
    const int result = ::ioctl(chip, GPIO_V2_GET_LINE_IOCTL, &request);
    if (result < 0)
        error = errno == EBUSY ? QStringLiteral("GPIO busy (another program is using the pin)") : lastError();
    ::close(chip);
    if (result < 0)
        return nullptr;
    ::fcntl(request.fd, F_SETFL, O_NONBLOCK);
    return std::unique_ptr<CaseFan>(new CaseFan(request.fd));
}

CaseFan::~CaseFan()
{
    ::close(m_fd);
}

double CaseFan::rpm()
{
    std::array<gpio_v2_line_event, 64> events;
    ssize_t bytes = 0;
    while ((bytes = ::read(m_fd, events.data(), sizeof(events))) > 0) {
        const std::size_t count = static_cast<std::size_t>(bytes) / sizeof(events[0]);
        for (std::size_t i = 0; i < count; ++i)
            m_tachometer.addPulse(static_cast<std::int64_t>(events[i].timestamp_ns));
    }
    timespec now{};
    ::clock_gettime(CLOCK_MONOTONIC, &now); // the clock the kernel stamps events with
    return m_tachometer.rpm(static_cast<std::int64_t>(now.tv_sec) * 1'000'000'000 + now.tv_nsec);
}
