#include "mainwindow.h"
#include "ui_mainwindow.h"

#include "appconstants.h"
#include "signalplotwidget.h"
#include "websocketdataserver.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QStatusBar>
#include <QStringList>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
{
    ui->setupUi(this);
    // MainWindow wires the application together; algorithm, networking, file
    // IO, and plotting stay in separate classes for easier maintenance.
    buildUi();
    startServer();

    connect(&m_refreshTimer, &QTimer::timeout, this, &MainWindow::refreshUi);
    m_refreshTimer.start(AppConstants::PlotRefreshMs);
}

MainWindow::~MainWindow()
{
    delete ui;
}

void MainWindow::buildUi()
{
    setWindowTitle("Real-time Morse Recognition");
    resize(1200, 760);

    m_tabs = new QTabWidget(this);
    setCentralWidget(m_tabs);

    QWidget *plotPage = new QWidget(m_tabs);
    QVBoxLayout *plotLayout = new QVBoxLayout(plotPage);
    plotLayout->setContentsMargins(12, 12, 12, 12);
    plotLayout->setSpacing(10);

    m_statusLabel = new QLabel(plotPage);
    m_statusLabel->setTextFormat(Qt::RichText);
    m_statusLabel->setWordWrap(true);
    m_statusLabel->setMinimumHeight(42);

    m_plotWidget = new SignalPlotWidget(plotPage);
    plotLayout->addWidget(m_statusLabel);
    plotLayout->addWidget(buildRecognitionControls());
    plotLayout->addWidget(m_plotWidget, 1);
    m_tabs->addTab(plotPage, "实时波形");

    QWidget *characterPage = new QWidget(m_tabs);
    QVBoxLayout *characterLayout = new QVBoxLayout(characterPage);
    characterLayout->setContentsMargins(12, 12, 12, 12);
    characterLayout->setSpacing(10);

    m_outputLabel = new QLabel("当前输出：-", characterPage);
    QFont outputFont = m_outputLabel->font();
    outputFont.setPointSize(18);
    outputFont.setBold(true);
    m_outputLabel->setFont(outputFont);

    m_characterLog = new QPlainTextEdit(characterPage);
    m_characterLog->setReadOnly(true);
    QFont logFont("Consolas");
    logFont.setPointSize(11);
    m_characterLog->setFont(logFont);
    m_characterLog->setPlaceholderText("基线完成后，识别到的 Morse 符号和字符会记录在这里。");

    characterLayout->addWidget(m_outputLabel);
    characterLayout->addWidget(m_characterLog, 1);
    m_tabs->addTab(characterPage, "字符记录");

    statusBar()->showMessage("正在初始化...");
}

QWidget *MainWindow::buildRecognitionControls()
{
    QWidget *panel = new QWidget(this);
    QHBoxLayout *layout = new QHBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);

    // All recognition thresholds are runtime controls because sensor amplitude
    // changes between users and hardware setups.
    auto addSpinBox = [layout](const QString &labelText,
                               double min,
                               double max,
                               double step,
                               double value) -> QDoubleSpinBox * {
        QLabel *label = new QLabel(labelText);
        QDoubleSpinBox *spinBox = new QDoubleSpinBox;
        spinBox->setRange(min, max);
        spinBox->setSingleStep(step);
        spinBox->setDecimals(1);
        spinBox->setValue(value);
        spinBox->setFixedWidth(86);
        layout->addWidget(label);
        layout->addWidget(spinBox);
        return spinBox;
    };

    const RecognitionSettings settings = m_recognizer.settings();
    m_thresholdSigmaSpinBox = addSpinBox("阈值系数", 0.5, 8.0, 0.1, settings.thresholdSigma);
    m_minPeakDeltaSpinBox = addSpinBox("最小峰值差", 0.0, 200.0, 1.0, settings.minPeakDelta);
    m_peakProminenceSpinBox = addSpinBox("峰突出度", 0.0, 100.0, 1.0, settings.peakProminence);
    m_peakRearmDeltaSpinBox = addSpinBox("重触发回落", 0.0, 100.0, 1.0, settings.peakRearmDelta);

    QPushButton *resetButton = new QPushButton("重新基线");
    resetButton->setFixedWidth(92);
    layout->addWidget(resetButton);
    layout->addStretch(1);

    const auto applyOnChange = [this]() {
        applyRecognitionSettings();
    };
    connect(m_thresholdSigmaSpinBox, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, applyOnChange);
    connect(m_minPeakDeltaSpinBox, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, applyOnChange);
    connect(m_peakProminenceSpinBox, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, applyOnChange);
    connect(m_peakRearmDeltaSpinBox, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, applyOnChange);
    connect(resetButton, &QPushButton::clicked, this, [this]() {
        const int currentFrameIndex = static_cast<int>(m_sampleCounter / AppConstants::ChannelCount);
        m_recognizer.reset(currentFrameIndex);
        applyRecognitionSettings();
        m_lastCharacterPayload.clear();
        statusBar()->showMessage("已重置识别器，请保持静止重新采集基线。");
    });

    return panel;
}

void MainWindow::startServer()
{
    const QString dataDir = QDir(QCoreApplication::applicationDirPath()).filePath("data_records");
    m_dataLogger = std::make_unique<DataLogger>(dataDir);

    m_server = new WebSocketDataServer(this);
    // Data flow: WebSocket JSON -> normalized samples -> CSV, plot cache, and
    // online Morse recognizer.
    connect(m_server, &WebSocketDataServer::samplesReceived, this, &MainWindow::handleSamples);
    connect(m_server, &WebSocketDataServer::clientConnected, this, [this](const QString &peer) {
        if (m_dataLogger->startNewFile()) {
            statusBar()->showMessage(QString("设备已连接: %1，CSV: %2")
                                         .arg(peer, QDir::toNativeSeparators(m_dataLogger->currentFilePath())));
        } else {
            statusBar()->showMessage(m_dataLogger->lastError());
        }
    });
    connect(m_server, &WebSocketDataServer::clientDisconnected, this, [this](const QString &) {
        m_dataLogger->close();
    });
    connect(m_server, &WebSocketDataServer::logMessage, this, [this](const QString &message) {
        statusBar()->showMessage(message);
    });

    if (!m_server->start(AppConstants::WebSocketPort)) {
        statusBar()->showMessage(QString("服务器启动失败: %1").arg(m_server->lastError()));
        return;
    }

    statusBar()->showMessage(QString("监听地址: %1，数据目录: %2")
                                 .arg(m_server->listenAddressText(), QDir::toNativeSeparators(dataDir)));
}

void MainWindow::handleSamples(const QVector<SensorSample> &samples)
{
    m_dataLogger->saveSamples(samples);

    for (const SensorSample &sample : samples) {
        // The plot stores every point, while the recognizer waits internally
        // until both channels from the same sample frame are available.
        appendSampleToPlot(sample);
        m_recognizer.updatePoint(sample.channel, sample.voltageMv);
    }
}

void MainWindow::refreshUi()
{
    // UI refresh is timer-driven and decoupled from packet arrival so bursts of
    // network data do not repaint the window for every packet.
    const MorseSnapshot snapshot = m_recognizer.snapshot();
    updateStatus(snapshot);
    updateCharacterPage(snapshot);

    const int frameIndex = static_cast<int>(m_sampleCounter / AppConstants::ChannelCount);
    m_plotWidget->setPlotData(m_plotSamples, snapshot.events, frameIndex);
}

void MainWindow::applyRecognitionSettings()
{
    RecognitionSettings settings;
    settings.thresholdSigma = m_thresholdSigmaSpinBox->value();
    settings.minPeakDelta = m_minPeakDeltaSpinBox->value();
    settings.peakProminence = m_peakProminenceSpinBox->value();
    settings.peakRearmDelta = m_peakRearmDeltaSpinBox->value();
    m_recognizer.setSettings(settings);
}

void MainWindow::updateStatus(const MorseSnapshot &snapshot)
{
    QStringList channelDebug;
    for (int channel = 0; channel < snapshot.baselines.size(); ++channel) {
        const double baseline = snapshot.baselines.value(channel);
        const double noise = snapshot.noiseStdValues.value(channel);
        const double threshold = snapshot.thresholds.value(channel);
        channelDebug << QString("CH%1 baseline=%2 noise=%3 threshold=%4")
                            .arg(channel + 1)
                            .arg(baseline, 0, 'f', 1)
                            .arg(noise, 0, 'f', 2)
                            .arg(threshold, 0, 'f', 1);
    }

    QString status;
    if (snapshot.state == "BASELINE_COLLECTING") {
        status = QString("<b>State:</b> Collecting baseline %1 / %2 frames. "
                         "Keep still and do not press. &nbsp;&nbsp; %3")
                     .arg(snapshot.baselineProgress)
                     .arg(snapshot.baselineTarget)
                     .arg(channelDebug.join(" &nbsp; "));
    } else {
        status = QString("<b>State:</b> Running &nbsp;&nbsp; "
                         "<b>Threshold:</b> %1 &nbsp;&nbsp; "
                         "<b>Committed:</b> %2 &nbsp;&nbsp; "
                         "<b>Sequence:</b> %3 &nbsp;&nbsp; "
                         "<b>Candidate:</b> %4 &nbsp;&nbsp; "
                         "<b>Display:</b> %5 &nbsp;&nbsp; "
                         "<b>Last:</b> %6")
                     .arg(channelDebug.join(" | "))
                     .arg(tailText(snapshot.committedText).isEmpty() ? "-" : tailText(snapshot.committedText))
                     .arg(snapshot.currentSequence.isEmpty() ? "-" : snapshot.currentSequence)
                     .arg(snapshot.currentCharacter.isEmpty() ? "-" : snapshot.currentCharacter)
                     .arg(tailText(snapshot.displayText).isEmpty() ? "-" : tailText(snapshot.displayText))
                     .arg(snapshot.lastEventDescription.isEmpty() ? "-" : snapshot.lastEventDescription);
    }

    m_statusLabel->setText(status);
}

void MainWindow::updateCharacterPage(const MorseSnapshot &snapshot)
{
    const QString displayText = snapshot.displayText.isEmpty() ? "-" : snapshot.displayText;
    m_outputLabel->setText(QString("当前输出：%1").arg(displayText));

    const QString payload = buildCharacterLog(snapshot);
    if (payload == m_lastCharacterPayload) {
        return;
    }

    m_characterLog->setPlainText(payload);
    m_characterLog->verticalScrollBar()->setValue(m_characterLog->verticalScrollBar()->maximum());
    m_lastCharacterPayload = payload;
}

void MainWindow::appendSampleToPlot(const SensorSample &sample)
{
    if (sample.channel < 0 || sample.channel >= AppConstants::ChannelCount) {
        return;
    }

    const double sampleX = static_cast<double>(m_sampleCounter / AppConstants::ChannelCount);
    QVector<QPointF> &points = m_plotSamples[sample.channel];
    points.append(QPointF(sampleX, sample.voltageMv));
    while (points.size() > AppConstants::PlotWindowSize) {
        points.removeFirst();
    }

    ++m_sampleCounter;
}

QString MainWindow::buildCharacterLog(const MorseSnapshot &snapshot) const
{
    QStringList lines;
    const QString displayText = snapshot.displayText.isEmpty() ? "-" : snapshot.displayText;
    lines << QString("采样频率：%1 Hz").arg(AppConstants::SampleRateHz)
          << QString("字母结束间隔：%1 个采样点（%2 ms）")
                 .arg(AppConstants::LetterEndGapSamples)
                 .arg(AppConstants::LetterEndGapMs)
          << QString("单词空格间隔：%1 个采样点（%2 ms）")
                 .arg(AppConstants::WordEndGapSamples)
                 .arg(AppConstants::WordEndGapMs)
          << ""
          << QString("已提交文本：%1").arg(snapshot.committedText.isEmpty() ? "-" : snapshot.committedText)
          << QString("当前电码：%1").arg(snapshot.currentSequence.isEmpty() ? "-" : snapshot.currentSequence)
          << QString("候选字符：%1（停顿后提交）").arg(snapshot.currentCharacter.isEmpty() ? "-" : snapshot.currentCharacter)
          << QString("最终输出：%1").arg(displayText)
          << ""
          << "识别事件（最近 120 条）："
          << "sample | ch  | symbol | sequence | candidate | delta  | value";

    const int start = std::max(0, static_cast<int>(snapshot.events.size()) - 120);
    if (snapshot.events.isEmpty()) {
        lines << "暂无识别事件";
    } else {
        for (int i = start; i < snapshot.events.size(); ++i) {
            const MorseEvent &event = snapshot.events[i];
            lines << QString("%1 | CH%2 | %3      | %4 | %5         | %6 | %7")
                         .arg(event.peakSample, 6)
                         .arg(event.displayChannel)
                         .arg(event.symbol)
                         .arg(event.sequence.leftJustified(8, ' '))
                         .arg(event.character.leftJustified(4, ' '))
                         .arg(event.delta, 6, 'f', 1)
                         .arg(event.value, 6, 'f', 1);
        }
    }

    return lines.join('\n');
}

QString MainWindow::tailText(const QString &text, int maxLength)
{
    if (text.size() <= maxLength) {
        return text;
    }

    return "..." + text.right(maxLength);
}
