// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// Tests for the tachometer arithmetic in fanspeed.cpp.  (Claiming a pin needs
// real hardware, so it isn't tested here.)

#include "fanspeed.h"

#include <QtTest>

namespace {
constexpr std::int64_t ms = 1'000'000;
}

class TestFanSpeed : public QObject {
    Q_OBJECT

private slots:
    void zeroBeforeAnyPulse()
    {
        Tachometer fan;
        QCOMPARE(fan.rpm(5000 * ms), 0.0);
        fan.addPulse(5001 * ms); // one pulse says nothing about speed
        QCOMPARE(fan.rpm(5002 * ms), 0.0);
    }

    void speedFromPulseInterval_data()
    {
        QTest::addColumn<int>("interval");
        QTest::addColumn<double>("rpm");
        QTest::newRow("fast") << 10 << 3000.0; // 100 Hz / 2 pulses per turn * 60
        QTest::newRow("medium") << 20 << 1500.0;
        QTest::newRow("slow") << 100 << 300.0;
        QTest::newRow("slower than the refresh rate") << 900 << 60 / 1.8;
    }
    void speedFromPulseInterval()
    {
        QFETCH(int, interval);
        QFETCH(double, rpm);
        Tachometer fan;
        std::int64_t now = 0;
        for (int i = 0; i < 5; ++i) {
            now += interval * ms;
            fan.addPulse(now);
        }
        QCOMPARE(fan.rpm(now), rpm);
    }

    void averagesTheInterval()
    {
        Tachometer fan;
        for (const int at : {0, 8, 20, 28, 40}) // unevenly spaced, 10 ms on average
            fan.addPulse(at * ms);
        QCOMPARE(fan.rpm(40 * ms), 3000.0);
        fan.addPulse(60 * ms); // measured from the last pulse of the previous call
        QCOMPARE(fan.rpm(60 * ms), 1500.0);
    }

    void bounceIsIgnored()
    {
        Tachometer fan;
        for (const int at : {0, 3, 10, 12, 20})
            fan.addPulse(at * ms);
        QCOMPARE(fan.rpm(20 * ms), 3000.0);
    }

    void stoppedFan()
    {
        Tachometer fan;
        fan.addPulse(0);
        fan.addPulse(10 * ms);
        QCOMPARE(fan.rpm(500 * ms), 3000.0);
        QCOMPARE(fan.rpm(1009 * ms), 3000.0); // still within the timeout
        QCOMPARE(fan.rpm(1011 * ms), 0.0);
        fan.addPulse(9000 * ms); // starts again: the long gap isn't an interval
        QCOMPARE(fan.rpm(9000 * ms), 0.0);
        fan.addPulse(9010 * ms);
        QCOMPARE(fan.rpm(9010 * ms), 3000.0);
    }
};

QTEST_GUILESS_MAIN(TestFanSpeed)
#include "test_fanspeed.moc"
