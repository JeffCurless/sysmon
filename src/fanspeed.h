// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// Optional case-fan tachometer on a GPIO pin.

#pragma once

#include <QString>

#include <cstdint>
#include <memory>
#include <optional>

// Works out a fan's speed from the times of its tachometer pulses (2 per turn).
class Tachometer {
public:
    // Pulses closer together than this are contact bounce.
    static constexpr std::int64_t kMinPulseNs = 5'000'000;
    // With no pulse for this long, the fan has stopped.
    static constexpr std::int64_t kStoppedNs = 1'000'000'000;
    static constexpr double kPulsesPerTurn = 2;

    // Adds a pulse seen at a (monotonic) time.
    void addPulse(std::int64_t timeNs);
    // Average RPM over the pulses added since the previous call.  Without any,
    // the previous value holds until the fan counts as stopped.
    double rpm(std::int64_t nowNs);

private:
    std::optional<std::int64_t> m_last; // last accepted pulse
    int m_intervals = 0;
    std::int64_t m_span = 0;
    double m_rpm = 0;
};

// Reads a tachometer through the kernel's GPIO interface.
//
// The kernel records a timestamp for every falling edge, and rpm() collects
// them, so the fan doesn't wake sysmon up between refreshes.  The pin is
// claimed (as an input with pull-up) while this object exists.
class CaseFan {
public:
    // Claims a BCM GPIO pin; on failure returns null and sets error.
    static std::unique_ptr<CaseFan> open(int pin, QString &error);
    ~CaseFan();
    CaseFan(const CaseFan &) = delete;
    CaseFan &operator=(const CaseFan &) = delete;

    // Current speed; 0 if the fan is stopped.
    double rpm();

private:
    explicit CaseFan(int fd) : m_fd(fd) {}

    int m_fd;
    Tachometer m_tachometer;
};
