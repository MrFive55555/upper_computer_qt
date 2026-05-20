#include "signalplotwidget.h"

#include "appconstants.h"

#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace {

const std::array<QColor, 2> ChannelColors = {
    QColor(220, 36, 36),
    QColor(0, 128, 255),
};

const std::array<QString, 2> ChannelNames = {
    QString("CH1 dot"),
    QString("CH2 dash"),
};

} // namespace

SignalPlotWidget::SignalPlotWidget(QWidget *parent)
    : QWidget(parent)
{
    setMinimumHeight(360);
    setAutoFillBackground(true);
}

void SignalPlotWidget::setPlotData(const std::array<QVector<QPointF>, 2> &samples,
                                   const QVector<MorseEvent> &events,
                                   int frameIndex)
{
    // MainWindow owns the incoming data stream. The plot widget keeps only a
    // render snapshot so painting stays independent from network reception.
    m_samples = samples;
    m_events = events;
    m_frameIndex = frameIndex;
    update();
}

void SignalPlotWidget::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), Qt::white);

    const QRectF area = plotArea();
    drawGrid(painter, area);
    drawAxes(painter, area);

    const int start = windowStart();
    for (int channel = 0; channel < AppConstants::ChannelCount; ++channel) {
        drawChannel(painter, m_samples[channel], ChannelColors[channel], start);
    }
    drawEvents(painter, m_events, start);
    drawLegend(painter, area);
}

void SignalPlotWidget::wheelEvent(QWheelEvent *event)
{
    const int delta = event->angleDelta().y();
    if (delta == 0) {
        event->ignore();
        return;
    }

    const double factor = delta > 0 ? 0.8 : 1.25;
    if (isYAxisWheelZoom(event)) {
        // Y zoom is available from the axis area or with Ctrl/Shift because
        // some touchpads do not reliably propagate modifier state.
        zoomYAxis(factor);
    } else {
        zoomXAxis(factor);
    }

    update();
    event->accept();
}

void SignalPlotWidget::mouseDoubleClickEvent(QMouseEvent *event)
{
    Q_UNUSED(event)
    m_visibleSampleWindow = 500;
    m_yMin = m_defaultYMin;
    m_yMax = m_defaultYMax;
    update();
}

QRectF SignalPlotWidget::plotArea() const
{
    return rect().adjusted(76, 24, -24, -70);
}

bool SignalPlotWidget::isYAxisWheelZoom(const QWheelEvent *event) const
{
    const Qt::KeyboardModifiers modifiers = event->modifiers() | QApplication::keyboardModifiers();
    const bool modifierRequested = modifiers.testFlag(Qt::ControlModifier)
                                   || modifiers.testFlag(Qt::ShiftModifier);
    // Rolling over the left tick-label area behaves like common plotting tools:
    // the axis under the cursor is the one that zooms.
    const bool cursorOnYAxis = event->position().x() < plotArea().left();
    return modifierRequested || cursorOnYAxis;
}

int SignalPlotWidget::visibleSampleWindow() const
{
    return std::clamp(m_visibleSampleWindow, 80, AppConstants::PlotWindowSize);
}

int SignalPlotWidget::windowStart() const
{
    return std::max(0, m_frameIndex - visibleSampleWindow());
}

void SignalPlotWidget::zoomXAxis(double factor)
{
    const int nextWindow = static_cast<int>(std::lround(m_visibleSampleWindow * factor));
    m_visibleSampleWindow = std::clamp(nextWindow, 80, AppConstants::PlotWindowSize);
}

void SignalPlotWidget::zoomYAxis(double factor)
{
    const double center = (m_yMin + m_yMax) / 2.0;
    const double currentRange = std::max(1.0, m_yMax - m_yMin);
    const double nextRange = std::clamp(currentRange * factor, 5.0, 50000.0);
    m_yMin = center - nextRange / 2.0;
    m_yMax = center + nextRange / 2.0;
}

QPointF SignalPlotWidget::mapToPlot(const QPointF &point, int windowStart) const
{
    const QRectF area = plotArea();
    // Points are stored in absolute sample coordinates. Painting remaps only
    // the visible tail window to widget pixels.
    const double relativeX = point.x() - windowStart;
    const double x = area.left() + relativeX / visibleSampleWindow() * area.width();
    const double normalizedY = (point.y() - m_yMin) / (m_yMax - m_yMin);
    const double y = area.bottom() - normalizedY * area.height();
    return {x, y};
}

void SignalPlotWidget::drawGrid(QPainter &painter, const QRectF &area) const
{
    painter.save();
    painter.setPen(QPen(QColor(220, 225, 232), 1));

    constexpr int xLines = 10;
    constexpr int yLines = 5;
    for (int i = 0; i <= xLines; ++i) {
        const double x = area.left() + area.width() * i / xLines;
        painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
    }
    for (int i = 0; i <= yLines; ++i) {
        const double y = area.top() + area.height() * i / yLines;
        painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
    }

    painter.restore();
}

void SignalPlotWidget::drawAxes(QPainter &painter, const QRectF &area) const
{
    painter.save();
    painter.setPen(QPen(QColor(45, 50, 58), 1.5));
    painter.drawRect(area);

    painter.setPen(QColor(55, 60, 68));
    const QFontMetrics metrics(painter.font());
    constexpr int yTicks = 5;
    for (int i = 0; i <= yTicks; ++i) {
        const double ratio = static_cast<double>(i) / yTicks;
        const double value = m_yMax - ratio * (m_yMax - m_yMin);
        const double y = area.top() + ratio * area.height();
        const QString label = QString::number(value, 'f', 0);
        painter.drawText(QRectF(6, y - metrics.height() / 2.0, 58, metrics.height()),
                         Qt::AlignRight | Qt::AlignVCenter,
                         label);
    }

    constexpr int xTicks = 10;
    const int start = windowStart();
    const int window = visibleSampleWindow();
    for (int i = 0; i <= xTicks; ++i) {
        const double ratio = static_cast<double>(i) / xTicks;
        const double x = area.left() + ratio * area.width();
        const int sample = start + static_cast<int>(std::lround(ratio * window));
        painter.drawLine(QPointF(x, area.bottom()), QPointF(x, area.bottom() + 5));
        painter.drawText(QRectF(x - 36, area.bottom() + 8, 72, metrics.height()),
                         Qt::AlignHCenter | Qt::AlignTop,
                         QString::number(sample));
    }

    painter.drawText(QRectF(area.left(), area.bottom() + 40, area.width(), 22),
                     Qt::AlignCenter,
                     "Sample Points");
    painter.save();
    painter.translate(18, area.center().y());
    painter.rotate(-90);
    painter.drawText(QRectF(-area.height() / 2, -12, area.height(), 22),
                     Qt::AlignCenter,
                     "Voltage (mV)");
    painter.restore();

    painter.drawText(QRectF(area.left(), area.top() - 20, area.width(), 16),
                     Qt::AlignRight | Qt::AlignVCenter,
                     QString("Y: %1 ~ %2 mV").arg(m_yMin, 0, 'f', 0).arg(m_yMax, 0, 'f', 0));

    painter.restore();
}

void SignalPlotWidget::drawLegend(QPainter &painter, const QRectF &area) const
{
    painter.save();
    QRectF legend(area.right() - 190, area.top() + 10, 170, 54);
    painter.setPen(QPen(QColor(210, 216, 224), 1));
    painter.setBrush(QColor(255, 255, 255, 235));
    painter.drawRoundedRect(legend, 4, 4);

    for (int channel = 0; channel < AppConstants::ChannelCount; ++channel) {
        const double y = legend.top() + 18 + channel * 22;
        painter.setPen(QPen(ChannelColors[channel], 2));
        painter.drawLine(QPointF(legend.left() + 12, y), QPointF(legend.left() + 40, y));
        painter.setPen(QColor(30, 34, 40));
        painter.drawText(QPointF(legend.left() + 48, y + 5), ChannelNames[channel]);
    }

    painter.restore();
}

void SignalPlotWidget::drawChannel(QPainter &painter,
                                   const QVector<QPointF> &points,
                                   const QColor &color,
                                   int windowStart) const
{
    if (points.size() < 2) {
        return;
    }

    QPainterPath path;
    bool started = false;
    for (const QPointF &point : points) {
        if (point.x() < windowStart) {
            continue;
        }

        const QPointF mapped = mapToPlot(point, windowStart);
        // A single path is much faster than drawing thousands of individual
        // line segments at the plot refresh rate.
        if (!started) {
            path.moveTo(mapped);
            started = true;
        } else {
            path.lineTo(mapped);
        }
    }

    painter.save();
    painter.setClipRect(plotArea());
    painter.setPen(QPen(color, 2));
    painter.drawPath(path);
    painter.restore();
}

void SignalPlotWidget::drawEvents(QPainter &painter, const QVector<MorseEvent> &events, int windowStart) const
{
    painter.save();
    painter.setClipRect(plotArea());
    painter.setPen(QPen(QColor(30, 30, 30), 1));

    for (const MorseEvent &event : events) {
        if (event.peakSample < windowStart || event.peakSample > windowStart + visibleSampleWindow()) {
            continue;
        }
        if (event.channel < 0 || event.channel >= AppConstants::ChannelCount) {
            continue;
        }

        painter.setBrush(ChannelColors[event.channel]);
        const QPointF position = mapToPlot(QPointF(event.peakSample, event.value), windowStart);
        painter.drawEllipse(position, 4.5, 4.5);
    }

    painter.restore();
}
