#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include "datalogger.h"
#include "morserecognizer.h"
#include "sensordata.h"

#include <QMainWindow>
#include <QPointF>
#include <QTimer>
#include <QVector>

#include <array>
#include <memory>

class QLabel;
class QPlainTextEdit;
class QDoubleSpinBox;
class QTabWidget;
class SignalPlotWidget;
class WebSocketDataServer;

QT_BEGIN_NAMESPACE
namespace Ui {
class MainWindow;
}
QT_END_NAMESPACE

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private:
    void buildUi();
    QWidget *buildRecognitionControls();
    void startServer();
    void handleSamples(const QVector<SensorSample> &samples);
    void refreshUi();
    void applyRecognitionSettings();
    void updateStatus(const MorseSnapshot &snapshot);
    void updateCharacterPage(const MorseSnapshot &snapshot);
    void appendSampleToPlot(const SensorSample &sample);
    QString buildCharacterLog(const MorseSnapshot &snapshot) const;
    static QString tailText(const QString &text, int maxLength = 48);

    Ui::MainWindow *ui;
    WebSocketDataServer *m_server = nullptr;
    SignalPlotWidget *m_plotWidget = nullptr;
    QTabWidget *m_tabs = nullptr;
    QLabel *m_statusLabel = nullptr;
    QLabel *m_outputLabel = nullptr;
    QPlainTextEdit *m_characterLog = nullptr;
    QDoubleSpinBox *m_thresholdSigmaSpinBox = nullptr;
    QDoubleSpinBox *m_minPeakDeltaSpinBox = nullptr;
    QDoubleSpinBox *m_peakProminenceSpinBox = nullptr;
    QDoubleSpinBox *m_peakRearmDeltaSpinBox = nullptr;
    QTimer m_refreshTimer;

    std::unique_ptr<DataLogger> m_dataLogger;
    MorseRecognizer m_recognizer;
    std::array<QVector<QPointF>, 2> m_plotSamples;
    qint64 m_sampleCounter = 0;
    QString m_lastCharacterPayload;
};
#endif // MAINWINDOW_H
