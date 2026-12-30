// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

// Rolling line charts, drawn with as little work as possible.
//
// A chart holds one sample per refresh for each of its lines.  The plot trails
// the newest sample by one refresh period and slides toward it in between, so
// the newest segment is revealed smoothly instead of the chart jumping.
//
// To keep that cheap, the lines are drawn once per sample into a "strip": an
// opaque image of the plot, one sample wider than what is shown.  Scrolling
// copies a different part of the strip to the screen, and only when it has
// moved by a whole pixel.  The rest of the chart (title, axis, legend) is only
// painted when it changes.

#pragma once

#include <QColor>
#include <QPixmap>
#include <QPolygonF>
#include <QStringList>
#include <QWidget>

#include <span>
#include <vector>

// Rounds off the corners of a line with a monotone cubic (Fritsch-Butland)
// curve.  It passes through every point and stays between the values of its two
// neighbours, so peaks keep their height and rates never dip below zero.  Each
// segment becomes steps points.  Points must be in increasing x order.
QPolygonF smoothPoints(const QPolygonF &points, int steps);

class RollingChart : public QWidget {
    Q_OBJECT

public:
    static constexpr int kWindow = 60;           // samples shown
    static constexpr int kCollapsedHeight = 20;  // of the bar that replaces a collapsed chart

    // A chart with a fixed Y axis and one line per name.
    RollingChart(const QString &title, const QStringList &seriesNames, double yMin, double yMax,
                 QWidget *parent = nullptr);

    // Adds one sample per line.  NaN means no reading, and leaves a gap.
    void append(std::span<const double> values);
    // Removes all samples.
    void clear();

    // Slides the plot toward the newest sample; fraction is the time since the
    // last append() in refresh periods.  It stops at 1, so a late sample
    // pauses the chart.
    void scrollTo(double fraction);
    // Pixels the plot moves per sample: 0 if scrolling wouldn't change it
    // because the chart is collapsed or hidden, or every line is flat.
    double scrollDistance() const;

    // Collapsing replaces the chart with a slim title bar; it keeps collecting.
    bool isExpanded() const { return m_expanded; }
    void setExpanded(bool expanded);

    // Width the legend needs, and the width to give it: stacked charts share
    // the widest, so that their time axes line up.
    int legendWidth() const;
    void setLegendWidth(int width);

    // The title, with its unit if the chart has one.
    QString title() const { return m_unit.isEmpty() ? m_title : m_title + " (" + m_unit + ")"; }
    const QStringList &seriesNames() const { return m_names; }
    // Samples held for one line, oldest first, as given to append().
    const std::vector<double> &samples(int series) const { return m_series.at(static_cast<std::size_t>(series)); }
    double axisMinimum() const { return m_yMin; }
    double axisMaximum() const { return m_yMax; }
    // Where the lines are drawn, inside the axis, title and legend.
    QRect plotRect() const { return m_plot; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    // The user clicked the title.
    void toggled(bool expanded);

protected:
    // Called after the samples change; may call setScale().
    virtual void updateScale() {}
    // Sets the Y axis, in units of divisor, and the unit shown in the title.
    void setScale(double maximum, double divisor, const QString &unit);
    double largestSample() const;

    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    double pixelsPerSample() const;
    int scrollOffset() const;
    int titleHeight() const;
    int axisWidth() const;
    void updateLayout();
    QRect stripRect() const;
    bool inTitle(const QPoint &position) const;
    bool allFlat() const;
    void drawStrip();
    void paintFrame(QPainter &painter);

    QString m_title;
    QString m_unit;
    QStringList m_names;
    std::vector<std::vector<double>> m_series;
    qint64 m_newest = 0; // position of the newest sample, counting from the start
    double m_yMin;
    double m_yMax;
    double m_divisor = 1;
    double m_fraction = 0;
    int m_legendWidth = 0;
    QRect m_plot; // kept, because measuring text for every frame is slow
    bool m_expanded = true;
    bool m_flat = false; // the plot looks the same wherever it is scrolled to

    QPixmap m_strip;
    bool m_stripValid = false;
    int m_shownOffset = 0; // the part of the strip on the screen
};

// A chart of bytes per second whose unit (Bytes/s, KiB/s, MiB/s, GiB/s) and Y
// axis follow the largest sample shown.
class RateChart : public RollingChart {
    Q_OBJECT

public:
    RateChart(const QString &title, const QStringList &seriesNames, QWidget *parent = nullptr);

    // The smallest power of two, at least 4, that is above value.
    static double axisCeiling(double value);

protected:
    void updateScale() override;
};
