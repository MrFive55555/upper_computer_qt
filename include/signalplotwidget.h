#ifndef SIGNALPLOTWIDGET_H
#define SIGNALPLOTWIDGET_H

#include "morserecognizer.h"

#include <QPointF>
#include <QVector>
#include <QWidget>

#include <array>

class QMouseEvent;
class QWheelEvent;

class SignalPlotWidget : public QWidget
{
    Q_OBJECT

public:
    explicit SignalPlotWidget(QWidget *parent = nullptr);

    void setPlotData(const std::array<QVector<QPointF>, 2> &samples,
                     const QVector<MorseEvent> &events,
                     int frameIndex);

protected:
    void paintEvent(QPaintEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    QRectF plotArea() const;
    bool isYAxisWheelZoom(const QWheelEvent *event) const;
    int visibleSampleWindow() const;
    int windowStart() const;
    void zoomXAxis(double factor);
    void zoomYAxis(double factor);
    QPointF mapToPlot(const QPointF &point, int windowStart) const;
    void drawGrid(QPainter &painter, const QRectF &area) const;
    void drawAxes(QPainter &painter, const QRectF &area) const;
    void drawLegend(QPainter &painter, const QRectF &area) const;
    void drawChannel(QPainter &painter,
                     const QVector<QPointF> &points,
                     const QColor &color,
                     int windowStart) const;
    void drawEvents(QPainter &painter, const QVector<MorseEvent> &events, int windowStart) const;

    std::array<QVector<QPointF>, 2> m_samples;
    QVector<MorseEvent> m_events;
    int m_frameIndex = 0;

    // X zoom keeps the plot anchored to the latest sample, like an oscilloscope.
    int m_visibleSampleWindow = 500;

    // Double-click restores both the sample window and the voltage range.
    double m_defaultYMin = -1000.0;
    double m_defaultYMax = 4000.0;
    double m_yMin = -1000.0;
    double m_yMax = 4000.0;
};

#endif // SIGNALPLOTWIDGET_H
