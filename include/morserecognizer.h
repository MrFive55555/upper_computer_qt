#ifndef MORSERECOGNIZER_H
#define MORSERECOGNIZER_H

#include "appconstants.h"

#include <QQueue>
#include <QString>
#include <QStringList>
#include <QVector>

// A confirmed peak after channel filtering and crosstalk suppression.
struct MorseEvent
{
    int channel = 0;
    int displayChannel = 1;
    QString symbol;
    int peakSample = 0;
    double delta = 0.0;
    double value = 0.0;
    QString sequence;
    QString character;
};

// Immutable UI-facing view of the recognizer state.
struct MorseSnapshot
{
    QString state;
    int baselineProgress = 0;
    int baselineTarget = 0;
    QVector<double> baselines;
    QVector<double> noiseStdValues;
    QVector<double> thresholds;
    QString committedText;
    QString currentSequence;
    QString currentCharacter;
    QString displayText;
    QString lastEventDescription;
    QVector<MorseEvent> events;
};

// Tuning values for peak detection. Lower values are more sensitive but also
// more likely to react to noise.
struct RecognitionSettings
{
    double thresholdSigma = AppConstants::ThresholdSigma;
    double minPeakDelta = AppConstants::MinPeakDelta;
    double peakProminence = AppConstants::PeakProminence;
    double peakRearmDelta = AppConstants::PeakRearmDelta;
};

class MorseRecognizer
{
public:
    MorseRecognizer();

    void reset(int startFrameIndex = 0);
    void updatePoint(int channel, double value);
    MorseSnapshot snapshot() const;
    void setSettings(const RecognitionSettings &settings);
    RecognitionSettings settings() const;

private:
    enum class State {
        BaselineCollecting,
        Running,
    };

    // A candidate is a raw per-channel peak before nearby channel peaks are
    // collapsed into a single Morse symbol.
    struct PeakCandidate
    {
        int channel = 0;
        int displayChannel = 1;
        QString symbol;
        int peakSample = 0;
        double delta = 0.0;
        double value = 0.0;
    };

    void processFrame(const QVector<double> &frame);
    void finishBaseline();
    PeakCandidate updateChannel(int channel, double rawValue, bool *hasCandidate);
    PeakCandidate detectConfirmedPeak(int channel, bool *hasCandidate);
    void addCandidate(const PeakCandidate &candidate);
    void finalizeOldClusterIfNeeded();
    void finalizeCluster();
    void appendSymbol(const PeakCandidate &event);
    void commitCurrentLetterIfTimeout();
    void commitWordSpaceIfTimeout();
    void commitCurrentLetter();

    static QString stateName(State state);
    static QString symbolForChannel(int channel);
    static QString decodeMorse(const QString &sequence);
    static double mean(const QVector<double> &values);
    static double standardDeviation(const QVector<double> &values);
    static double robustNoiseStd(const QVector<double> &values, double center);
    static double median(QVector<double> values);

    State m_state = State::BaselineCollecting;
    // Absolute sample-frame index shared with the plot. Keeping this absolute
    // after a baseline reset makes recognized peak markers line up with the
    // plot x-axis, which continues scrolling globally.
    int m_frameIndex = 0;

    // The hardware sends one point per channel. Recognition runs only after a
    // complete CH1/CH2 frame is available, so both channels share one sample id.
    QVector<double> m_pendingFrame;
    QVector<bool> m_pendingChannels;

    QVector<QVector<double>> m_baselineSamples;
    QVector<double> m_baseline;
    QVector<double> m_noiseStd;
    QVector<QQueue<double>> m_rawHistory;
    QVector<QVector<double>> m_smoothedHistory;
    QVector<QVector<double>> m_baselineHistory;
    QVector<QVector<double>> m_thresholdHistory;
    QVector<int> m_lastPeakSample;
    QVector<bool> m_peakArmed;

    QVector<PeakCandidate> m_currentCluster;
    QVector<MorseEvent> m_recognizedEvents;
    QString m_committedText;
    QStringList m_currentSymbols;
    QString m_currentCharacter;
    int m_lastEventSample = -1;
    QString m_lastEventDescription;
    bool m_wordSpacePending = false;
    RecognitionSettings m_settings;
};

#endif // MORSERECOGNIZER_H
