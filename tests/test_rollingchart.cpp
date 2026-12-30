// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// Tests for rollingchart.cpp: samples, units, scrolling and what is drawn.

#include "rollingchart.h"

#include <QImage>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QtTest>

#include <cmath>
#include <limits>

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kKiB = 1024;
constexpr double kMiB = kKiB * 1024;
constexpr double kGiB = kMiB * 1024;

void add(RollingChart &chart, std::vector<double> values) { chart.append(values); }

// Counts the paint events a widget gets.
class PaintCounter : public QObject {
public:
    explicit PaintCounter(QWidget *widget) { widget->installEventFilter(this); }
    int count = 0;

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        count += event->type() == QEvent::Paint ? 1 : 0;
        return false;
    }
};

// Shows a chart, which also makes its size take effect.
void show(RollingChart &chart, int width)
{
    chart.resize(width, 180);
    chart.show();
    if (!QTest::qWaitForWindowExposed(&chart))
        qFatal("the chart did not appear");
}

QImage plotImage(RollingChart &chart) { return chart.grab(chart.plotRect()).toImage(); }

// True if part of the image is close to a colour.
bool shows(const QImage &image, const QColor &color)
{
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor pixel = image.pixelColor(x, y);
            if (std::abs(pixel.red() - color.red()) + std::abs(pixel.green() - color.green())
                    + std::abs(pixel.blue() - color.blue()) < 12)
                return true;
        }
    }
    return false;
}

const QColor kFirstLine(0x38, 0xad, 0x6b);

} // namespace

class TestRollingChart : public QObject {
    Q_OBJECT

private slots:
    // --- Samples ---

    void windowTrimsOldSamples()
    {
        RollingChart chart("Test", {"a", "b"}, 0, 100);
        for (int i = 0; i < 100; ++i)
            add(chart, {double(i), kNaN});
        QCOMPARE(chart.samples(0).size(), std::size_t(63)); // shown + newest + two past the edge
        QCOMPARE(chart.samples(0).front(), 37.0);
        QCOMPARE(chart.samples(0).back(), 99.0);
        QVERIFY(std::isnan(chart.samples(1).back()));
        add(chart, {1}); // a missing value counts as no reading
        QVERIFY(std::isnan(chart.samples(1).back()));
        chart.clear();
        QVERIFY(chart.samples(0).empty());
    }

    // --- Smoothing ---

    void smoothCurveDoesNotOvershoot()
    {
        const QList<double> samples{0, 0, 95, 0, 2, 40, 40, 95, 95, 5, 0};
        QPolygonF points;
        for (qsizetype i = 0; i < samples.size(); ++i)
            points << QPointF(double(i), samples[i]);
        const QPolygonF curve = smoothPoints(points, 8);
        QCOMPARE(curve.size(), (samples.size() - 1) * 8 + 1);
        for (qsizetype i = 0; i < curve.size(); ++i) {
            const qsizetype left = std::min(i / 8, samples.size() - 2);
            const auto [low, high] = std::minmax(samples[left], samples[left + 1]);
            QVERIFY(curve[i].y() >= low - 1e-9 && curve[i].y() <= high + 1e-9);
            if (i % 8 == 0)
                QCOMPARE(curve[i], points[i / 8]);
        }
        QCOMPARE(smoothPoints(points.mid(0, 2), 8), QPolygonF(points.mid(0, 2)));
    }

    // --- Units ---

    void axisCeiling()
    {
        for (const auto &[value, ceiling] : QList<std::pair<double, double>>{
                 {0, 4}, {3.9, 4}, {4, 8}, {100, 128}, {1000, 1024}, {1023.9, 1024}, {1024, 2048}, {5000, 8192}})
            QCOMPARE(RateChart::axisCeiling(value), ceiling);
    }

    void unitFollowsLargestSample()
    {
        RateChart chart("Disk I/O", {"Read", "Write"});
        QCOMPARE(chart.title(), QString("Disk I/O (Bytes/s)"));
        add(chart, {500, 1000});
        QCOMPARE(chart.title(), QString("Disk I/O (Bytes/s)"));
        QCOMPARE(chart.axisMaximum(), 1024.0);
        add(chart, {4 * kMiB, 0}); // straight to the right unit
        QCOMPARE(chart.title(), QString("Disk I/O (MiB/s)"));
        QCOMPARE(chart.axisMaximum(), 8.0);
        add(chart, {5000 * kGiB, 0}); // beyond the last unit the axis just grows
        QCOMPARE(chart.title(), QString("Disk I/O (GiB/s)"));
        QCOMPARE(chart.axisMaximum(), 8192.0);
        for (int i = 0; i < 62; ++i)
            add(chart, {0, 0});
        QCOMPARE(chart.title(), QString("Disk I/O (GiB/s)")); // just past the left edge
        add(chart, {0, 3 * kKiB});
        QCOMPARE(chart.title(), QString("Disk I/O (KiB/s)"));
        chart.clear();
        QCOMPARE(chart.title(), QString("Disk I/O (Bytes/s)"));
    }

    void randomTrafficStaysOnTheChart()
    {
        const QMap<QString, double> units{{"Bytes/s", 1}, {"KiB/s", kKiB}, {"MiB/s", kMiB}, {"GiB/s", kGiB}};
        QRandomGenerator random(12345); // the same every time
        for (int run = 0; run < 100; ++run) {
            RateChart chart("Net", {"Rx", "Tx"});
            for (int i = 0; i < 150; ++i) {
                const auto rate = [&] {
                    switch (random.bounded(4)) {
                    case 0: return 0.0;
                    case 1: return kNaN;
                    case 2: return double(random.bounded(2000));
                    default: return std::exp2(random.bounded(60.0));
                    }
                };
                add(chart, {rate(), rate()});
                double largest = 0;
                for (const int series : {0, 1}) {
                    for (const double value : chart.samples(series))
                        largest = std::fmax(largest, value);
                }
                const double divisor = units.value(chart.title().section('(', 1).chopped(1));
                QVERIFY(divisor > 0);
                QVERIFY(largest / divisor < chart.axisMaximum());
                QVERIFY(divisor == 1 || largest / divisor >= 1);
            }
        }
    }

    // --- Drawing and scrolling ---

    void scrollingRepaintsOnlyForWholePixels()
    {
        RollingChart chart("Test", {"a", "b"}, 0, 100);
        show(chart, 1000);
        for (int i = 0; i < 5; ++i)
            add(chart, {double(i) * 20, 50});
        QCoreApplication::processEvents();
        const double step = chart.scrollDistance();
        QCOMPARE(step, chart.plotRect().width() / 60.0);

        PaintCounter paints(&chart);
        constexpr int kFrames = 200;
        for (int i = 0; i <= kFrames; ++i) {
            chart.scrollTo(double(i) / kFrames);
            QCoreApplication::processEvents();
        }
        QVERIFY(paints.count >= std::floor(step) && paints.count <= std::ceil(step) + 1);
        const int atEnd = paints.count;
        chart.scrollTo(3.0); // the next sample is late: wait there
        QCoreApplication::processEvents();
        QCOMPARE(paints.count, atEnd);
    }

    void linesDoNotJumpWhenASampleArrives()
    {
        RollingChart chart("Test", {"a"}, 0, 100);
        show(chart, 977); // a fractional number of pixels per sample
        QRandomGenerator random(1);
        for (int i = 0; i < 80; ++i)
            add(chart, {double(random.bounded(100))});
        for (int i = 0; i < 5; ++i) {
            chart.scrollTo(1);
            const QImage before = plotImage(chart);
            add(chart, {double(random.bounded(100))});
            const QImage after = plotImage(chart);
            // The same stretch of time, so the same pixels; only the last
            // segments change shape as their neighbour arrives.  (Where a line
            // is cut off, in the first two columns, antialiasing may differ.)
            const QRect settled(2, 0, before.width() * 9 / 10, before.height());
            QCOMPARE(after.copy(settled), before.copy(settled));
            chart.scrollTo(0.5);
            QVERIFY(plotImage(chart).copy(settled) != before.copy(settled));
        }
    }

    void missingReadingsLeaveAGap()
    {
        RollingChart chart("Test", {"a"}, 0, 100);
        show(chart, 1000);
        for (int i = 0; i < 70; ++i)
            add(chart, {i >= 30 && i < 50 ? kNaN : 40.0});
        const QImage image = plotImage(chart);
        const int step = image.width() / 60;
        QVERIFY(shows(image.copy(0, 0, step * 15, image.height()), kFirstLine));
        QVERIFY(!shows(image.copy(step * 25, 0, step * 10, image.height()), kFirstLine));
        QVERIFY(shows(image.copy(step * 45, 0, step * 14, image.height()), kFirstLine));
    }

    void flatLinesDoNotScroll()
    {
        RollingChart chart("Fan Speed", {"fan"}, 0, 6000);
        show(chart, 500);
        for (int i = 0; i < 70; ++i)
            add(chart, {3000});
        QCoreApplication::processEvents();
        QCOMPARE(chart.scrollDistance(), 0.0);
        PaintCounter paints(&chart);
        add(chart, {3000});
        QCoreApplication::processEvents();
        QCOMPARE(paints.count, 0);
        QVERIFY(shows(plotImage(chart), kFirstLine));
        add(chart, {4000}); // and starts again
        QVERIFY(chart.scrollDistance() > 0);
    }

    // --- Collapsing ---

    void titleClickCollapses()
    {
        RollingChart chart("Test", {"a", "b"}, 0, 100);
        show(chart, 1000);
        QSignalSpy toggled(&chart, &RollingChart::toggled);
        QTest::mouseClick(&chart, Qt::LeftButton, {}, chart.plotRect().center());
        QCOMPARE(toggled.count(), 0);
        QTest::mouseMove(&chart, QPoint(500, 5));
        QTRY_COMPARE(chart.cursor().shape(), Qt::PointingHandCursor);
        QTest::mouseClick(&chart, Qt::LeftButton, {}, QPoint(500, 5));
        QCOMPARE(toggled.count(), 1);
        QVERIFY(!chart.isExpanded());
        QCOMPARE(chart.minimumSizeHint().height(), RollingChart::kCollapsedHeight);
        QCOMPARE(chart.scrollDistance(), 0.0);
        add(chart, {1, 2}); // still collects
        QCOMPARE(chart.samples(0).size(), std::size_t(1));
        QTest::mouseClick(&chart, Qt::LeftButton, {}, QPoint(500, 10));
        QVERIFY(chart.isExpanded());
    }

    void manySeriesFitTheLegend()
    {
        QStringList names;
        for (int i = 0; i < 20; ++i)
            names << QString("interface%1 Write").arg(i);
        RollingChart one("Test", names.mid(0, 1), 0, 100);
        RollingChart few("Test", names.mid(0, 4), 0, 100);
        RollingChart many("Test", names, 0, 100);
        QCOMPARE(one.legendWidth(), 0);
        QVERIFY(few.legendWidth() > 0);
        QVERIFY(many.legendWidth() > 2 * few.legendWidth()); // three columns
    }
};

QTEST_MAIN(TestRollingChart)
#include "test_rollingchart.moc"
