// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Jeff Curless
// See the LICENSE file in the project root for the full license text.

#include "rollingchart.h"

#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace {

// Three more than are shown: the newest, not reached yet, and two past the left
// edge.  The lines need one to reach the edge, and the other keeps the curve's
// shape there from changing when the oldest sample goes.
constexpr std::size_t kKept = RollingChart::kWindow + 3;

constexpr int kSmoothSteps = 5;      // points drawn per sample interval
constexpr double kLineWidth = 2;
constexpr int kStripMargin = 2;      // above and below the plot, so lines at its edges aren't cut
constexpr int kGridIntervals = 4;
constexpr int kTickLength = 5;
constexpr int kMarkerSize = 7;
constexpr int kLegendGap = 11;       // between the plot and the legend
constexpr int kLegendSpacing = 23;   // between legend rows, when there is room
constexpr int kLegendRows = 8;       // per column; as many as fit at the minimum window size
constexpr int kMinPlotHeight = 100;

const QColor kBackgroundTop(0x2e, 0x30, 0x3a);
const QColor kBackgroundBottom(0x12, 0x12, 0x18);
const QColor kGridColor(0x86, 0x87, 0x8c);
const QColor kTitleColor(0xcc, 0xcc, 0xcc);

QColor seriesColor(qsizetype index)
{
    static const std::array<QColor, 10> colors{
        QColor(0x38, 0xad, 0x6b), QColor(0x3c, 0x84, 0xa7), QColor(0xeb, 0x88, 0x17), QColor(0x7b, 0x7f, 0x8c),
        QColor(0xbf, 0x59, 0x3e), QColor(0xc9, 0x6f, 0xc4), QColor(0xd9, 0xc7, 0x4a), QColor(0x5f, 0xc9, 0xd6),
        QColor(0x9a, 0x86, 0xe0), QColor(0xe8, 0x9a, 0xa0)};
    return colors[static_cast<std::size_t>(index) % colors.size()];
}

QFont scaledFont(QFont font, int points, bool bold = false)
{
    font.setPointSize(points);
    font.setBold(bold);
    return font;
}

QFont titleFont(const QFont &base) { return scaledFont(base, 9, true); }
QFont labelFont(const QFont &base) { return scaledFont(base, 9); }
QFont legendFont(const QFont &base) { return scaledFont(base, 8); }

qsizetype legendColumns(qsizetype entries) { return (entries + kLegendRows - 1) / kLegendRows; }

} // namespace

QPolygonF smoothPoints(const QPolygonF &points, int steps)
{
    const qsizetype n = points.size();
    if (n < 3 || steps < 2)
        return points;
    const auto width = [&](qsizetype i) { return points[i + 1].x() - points[i].x(); };
    const auto slope = [&](qsizetype i) { return (points[i + 1].y() - points[i].y()) / width(i); };
    // Zero at peaks, valleys and flats; otherwise a weighted harmonic mean of
    // the slopes on either side, which keeps the curve monotone.
    const auto tangent = [&](qsizetype i) {
        if (i == 0)
            return slope(0);
        if (i == n - 1)
            return slope(n - 2);
        const double before = slope(i - 1);
        const double after = slope(i);
        if (before * after <= 0)
            return 0.0;
        const double w1 = 2 * width(i) + width(i - 1);
        const double w2 = width(i) + 2 * width(i - 1);
        return (w1 + w2) / (w1 / before + w2 / after);
    };

    QPolygonF curve;
    curve.reserve((n - 1) * steps + 1);
    double left = tangent(0);
    for (qsizetype i = 0; i < n - 1; ++i) {
        const double right = tangent(i + 1);
        const double dx = width(i);
        const double y0 = points[i].y();
        const double y1 = points[i + 1].y();
        for (int k = 0; k < steps; ++k) {
            const double t = static_cast<double>(k) / steps;
            const double t2 = t * t;
            const double t3 = t2 * t;
            curve << QPointF(points[i].x() + t * dx,
                             (2 * t3 - 3 * t2 + 1) * y0 + (t3 - 2 * t2 + t) * left * dx
                                 + (3 * t2 - 2 * t3) * y1 + (t3 - t2) * right * dx);
        }
        left = right;
    }
    curve << points.last();
    return curve;
}

// --- RollingChart: data ---------------------------------------------------

RollingChart::RollingChart(const QString &title, const QStringList &seriesNames, double yMin, double yMax,
                           QWidget *parent)
    : QWidget(parent), m_title(title), m_names(seriesNames), m_series(static_cast<std::size_t>(seriesNames.size())),
      m_yMin(yMin), m_yMax(yMax)
{
    setAttribute(Qt::WA_OpaquePaintEvent); // paintEvent covers every pixel
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_legendWidth = legendWidth();
    updateLayout();
}

void RollingChart::append(std::span<const double> values)
{
    ++m_newest;
    for (std::size_t i = 0; i < m_series.size(); ++i) {
        auto &samples = m_series[i];
        if (samples.size() == kKept)
            samples.erase(samples.begin());
        samples.push_back(i < values.size() ? values[i] : std::numeric_limits<double>::quiet_NaN());
    }
    updateScale();

    const bool wasFlat = std::exchange(m_flat, allFlat());
    m_fraction = 0;
    if (wasFlat && m_flat && m_stripValid)
        return; // nothing on the screen changes
    m_stripValid = false;
    if (m_expanded)
        update(stripRect());
}

void RollingChart::clear()
{
    for (auto &samples : m_series)
        samples.clear();
    m_flat = false;
    m_stripValid = false;
    updateScale();
    update();
}

// True if every line is horizontal right across the plot.
bool RollingChart::allFlat() const
{
    return std::all_of(m_series.begin(), m_series.end(), [](const std::vector<double> &samples) {
        return samples.size() == kKept
               && std::all_of(samples.begin(), samples.end(), [&](double v) { return v == samples.front(); });
    });
}

double RollingChart::largestSample() const
{
    double largest = 0;
    for (const auto &samples : m_series) {
        for (const double value : samples)
            largest = std::fmax(largest, value); // ignores NaN
    }
    return largest;
}

void RollingChart::setScale(double maximum, double divisor, const QString &unit)
{
    if (maximum == m_yMax && divisor == m_divisor && unit == m_unit)
        return;
    m_yMax = maximum;
    m_divisor = divisor;
    m_unit = unit;
    updateLayout(); // repaints the title and axis labels too
}

// --- RollingChart: scrolling ----------------------------------------------

// In device pixels, like everything about the strip.
double RollingChart::pixelsPerSample() const
{
    return m_plot.width() * devicePixelRatioF() / kWindow;
}

double RollingChart::scrollDistance() const
{
    return m_expanded && !m_flat && isVisible() ? pixelsPerSample() : 0;
}

// How far into the strip the left edge of the plot is.  The strip starts at a
// whole pixel counted from the very first sample, so a sample is always drawn
// at the same sub-pixel position and lines don't shimmer from one to the next.
int RollingChart::scrollOffset() const
{
    const double step = pixelsPerSample();
    const double start = static_cast<double>(m_newest - 1 - kWindow) * step;
    return static_cast<int>(std::lround(start + m_fraction * step - std::floor(start)));
}

void RollingChart::scrollTo(double fraction)
{
    m_fraction = std::clamp(fraction, 0.0, 1.0);
    if (scrollDistance() > 0 && scrollOffset() != m_shownOffset)
        update(stripRect());
}

// --- RollingChart: layout -------------------------------------------------

int RollingChart::titleHeight() const
{
    return QFontMetrics(titleFont(font())).height() + 8;
}

int RollingChart::axisWidth() const
{
    const QFontMetrics metrics(labelFont(font()));
    // Room for four digits even if not needed, so stacked plots line up.
    const int digits = std::max(metrics.horizontalAdvance(QStringLiteral("0000")),
                                metrics.horizontalAdvance(QString::number(std::llround(m_yMax))));
    return digits + kTickLength + 8;
}

// Works out where the plot goes, and has everything drawn again.
void RollingChart::updateLayout()
{
    const int halfLabel = QFontMetrics(labelFont(font())).height() / 2;
    m_plot = rect().adjusted(axisWidth(), titleHeight() + halfLabel, -m_legendWidth - 2, -halfLabel - 4);
    m_stripValid = false;
    update();
}

void RollingChart::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    updateLayout();
}

void RollingChart::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::FontChange)
        updateLayout();
}

QRect RollingChart::stripRect() const
{
    return m_plot.adjusted(0, -kStripMargin, 0, kStripMargin);
}

int RollingChart::legendWidth() const
{
    if (m_names.size() < 2)
        return 0;
    const QFontMetrics metrics(legendFont(font()));
    int widest = 0;
    for (const auto &name : m_names)
        widest = std::max(widest, metrics.horizontalAdvance(name));
    const int column = kLegendGap + kMarkerSize + 6 + widest;
    return static_cast<int>(legendColumns(m_names.size())) * column + 8;
}

void RollingChart::setLegendWidth(int width)
{
    m_legendWidth = width;
    updateLayout();
}

QSize RollingChart::sizeHint() const
{
    return m_expanded ? QSize(400, 180) : minimumSizeHint();
}

QSize RollingChart::minimumSizeHint() const
{
    if (!m_expanded)
        return {100, kCollapsedHeight};
    const int aroundPlot = height() - m_plot.height();
    return {250, aroundPlot + kMinPlotHeight};
}

// --- RollingChart: title clicks -------------------------------------------

void RollingChart::setExpanded(bool expanded)
{
    if (expanded == m_expanded)
        return;
    m_expanded = expanded;
    setSizePolicy(QSizePolicy::Expanding, expanded ? QSizePolicy::Expanding : QSizePolicy::Fixed);
    m_stripValid = false;
    if (!expanded)
        m_strip = QPixmap(); // not needed for now
    updateGeometry();
    update();
}

bool RollingChart::inTitle(const QPoint &position) const
{
    return !m_expanded || position.y() < titleHeight();
}

void RollingChart::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || !inTitle(event->position().toPoint())) {
        QWidget::mousePressEvent(event);
        return;
    }
    setExpanded(!m_expanded);
    emit toggled(m_expanded);
}

void RollingChart::mouseMoveEvent(QMouseEvent *event)
{
    const auto shape = inTitle(event->position().toPoint()) ? Qt::PointingHandCursor : Qt::ArrowCursor;
    if (cursor().shape() != shape)
        setCursor(shape);
}

// --- RollingChart: painting -----------------------------------------------

void RollingChart::paintEvent(QPaintEvent *event)
{
    QPainter painter(this);
    const QRect target = stripRect();
    if (!m_expanded || !target.contains(event->rect()))
        paintFrame(painter);
    if (!m_expanded || m_plot.isEmpty())
        return;

    const double ratio = devicePixelRatioF();
    const QSize shown(qRound(target.width() * ratio), qRound(target.height() * ratio));
    const QSize needed(shown.width() + static_cast<int>(std::ceil(pixelsPerSample())) + 2, shown.height());
    if (m_strip.size() != needed) {
        m_strip = QPixmap(needed);
        m_stripValid = false;
    }
    if (!m_stripValid)
        drawStrip();
    m_shownOffset = scrollOffset();
    painter.setCompositionMode(QPainter::CompositionMode_Source); // opaque: a plain copy
    painter.drawPixmap(QRectF(target), m_strip, QRectF(QPointF(m_shownOffset, 0), QSizeF(shown)));
}

static QLinearGradient backgroundGradient(double top, double height)
{
    QLinearGradient gradient(0, top, 0, top + height);
    gradient.setColorAt(0, kBackgroundTop);
    gradient.setColorAt(1, kBackgroundBottom);
    return gradient;
}

// Draws the grid and lines for every sample held.
void RollingChart::drawStrip()
{
    m_stripValid = true;
    const double ratio = devicePixelRatioF();
    const QRect plot = m_plot;
    const double plotTop = kStripMargin * ratio;
    const double plotHeight = plot.height() * ratio;

    QPainter painter(&m_strip);
    painter.fillRect(m_strip.rect(), backgroundGradient(-stripRect().top() * ratio, height() * ratio));
    painter.setPen(QPen(kGridColor, ratio));
    for (int i = 0; i <= kGridIntervals; ++i) {
        const int y = qRound(plotTop + plotHeight * i / kGridIntervals);
        painter.drawLine(0, y, m_strip.width(), y);
    }

    const double step = pixelsPerSample();
    const double origin = std::floor(static_cast<double>(m_newest - 1 - kWindow) * step);
    const double scale = plotHeight / (m_yMax - m_yMin);
    painter.setRenderHint(QPainter::Antialiasing);
    for (std::size_t s = 0; s < m_series.size(); ++s) {
        const auto &samples = m_series[s];
        const auto count = static_cast<qint64>(samples.size());
        // Bevel joins look the same as round ones on a smooth curve, for much less work.
        painter.setPen(QPen(seriesColor(static_cast<qsizetype>(s)), kLineWidth * ratio, Qt::SolidLine,
                            Qt::SquareCap, Qt::BevelJoin));
        QPolygonF run; // samples up to the next gap
        for (qint64 i = 0; i <= count; ++i) {
            const double value =
                i < count ? samples[static_cast<std::size_t>(i)] : std::numeric_limits<double>::quiet_NaN();
            if (!std::isnan(value)) {
                const double x = static_cast<double>(m_newest - (count - 1 - i)) * step - origin;
                run << QPointF(x, plotTop + plotHeight - (value / m_divisor - m_yMin) * scale);
                continue;
            }
            if (run.size() == 1)
                painter.drawPoint(run.first());
            else if (run.size() > 1)
                painter.drawPolyline(smoothPoints(run, kSmoothSteps));
            run.clear();
        }
    }
}

// Draws everything except the plot: background, title, Y axis and legend.
void RollingChart::paintFrame(QPainter &painter)
{
    painter.fillRect(rect(), backgroundGradient(0, height()));
    painter.setPen(kTitleColor);
    painter.setFont(titleFont(font()));
    if (!m_expanded) {
        painter.drawText(rect().adjusted(6, 0, -6, 0), Qt::AlignLeft | Qt::AlignVCenter,
                         QStringLiteral("▶ ") + title());
        return;
    }
    painter.drawText(QRect(0, 0, width(), titleHeight()), Qt::AlignCenter, QStringLiteral("▼ ") + title());

    const QRect plot = m_plot;
    painter.setFont(labelFont(font()));
    const int labelHeight = painter.fontMetrics().height();
    for (int i = 0; i <= kGridIntervals; ++i) {
        const int y = plot.top() + qRound(static_cast<double>(plot.height()) * i / kGridIntervals);
        const double value = m_yMax - (m_yMax - m_yMin) * i / kGridIntervals;
        painter.setPen(kGridColor);
        painter.drawLine(plot.left() - kTickLength, y, plot.left() - 1, y);
        painter.setPen(Qt::white);
        painter.drawText(QRect(0, y - labelHeight / 2, plot.left() - kTickLength - 2, labelHeight),
                         Qt::AlignRight | Qt::AlignVCenter, QString::number(std::llround(value)));
    }
    painter.fillRect(QRect(plot.left() - 2, plot.top(), 2, plot.height() + 1), kGridColor);

    const qsizetype entries = m_names.size();
    if (entries < 2)
        return;
    painter.setFont(legendFont(font()));
    const qsizetype columns = legendColumns(entries);
    const qsizetype rows = (entries + columns - 1) / columns;
    const double spacing = std::min<double>(kLegendSpacing, static_cast<double>(plot.height()) / static_cast<double>(rows));
    const double columnWidth = (m_legendWidth - 8.0) / static_cast<double>(columns);
    const double top = plot.center().y() - spacing * static_cast<double>(rows) / 2;
    for (qsizetype i = 0; i < entries; ++i) {
        const qsizetype column = i / rows;
        const QRectF row(plot.right() + kLegendGap + columnWidth * static_cast<double>(column),
                         top + spacing * static_cast<double>(i % rows), columnWidth, spacing);
        painter.fillRect(QRectF(row.left(), row.center().y() - kMarkerSize / 2.0, kMarkerSize, kMarkerSize).toRect(),
                         seriesColor(i));
        painter.drawText(row.adjusted(kMarkerSize + 6, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, m_names[i]);
    }
}

// --- RateChart ------------------------------------------------------------

RateChart::RateChart(const QString &title, const QStringList &seriesNames, QWidget *parent)
    : RollingChart(title, seriesNames, 0, 1, parent)
{
    RateChart::updateScale();
}

double RateChart::axisCeiling(double value)
{
    double ceiling = 4;
    while (ceiling <= value)
        ceiling *= 2;
    return ceiling;
}

void RateChart::updateScale()
{
    static const std::array<QString, 4> units{QStringLiteral("Bytes/s"), QStringLiteral("KiB/s"),
                                              QStringLiteral("MiB/s"), QStringLiteral("GiB/s")};
    const double largest = largestSample();
    std::size_t unit = 0;
    double divisor = 1;
    while (unit + 1 < units.size() && largest >= divisor * 1024) {
        ++unit;
        divisor *= 1024;
    }
    // An idle chart gets a roomier axis than its (zero) samples need.
    setScale(largest <= 1 ? 512 : axisCeiling(largest / divisor), divisor, units[unit]);
}
