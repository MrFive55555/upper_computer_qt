#include "morserecognizer.h"

#include "appconstants.h"

#include <QHash>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

const QHash<QString, QString> &morseTable()
{
    // Static local storage keeps lookup cheap and avoids rebuilding the table
    // for every committed letter.
    static const QHash<QString, QString> table = {
        {".-", "A"}, {"-...", "B"}, {"-.-.", "C"}, {"-..", "D"},
        {".", "E"}, {"..-.", "F"}, {"--.", "G"}, {"....", "H"},
        {"..", "I"}, {".---", "J"}, {"-.-", "K"}, {".-..", "L"},
        {"--", "M"}, {"-.", "N"}, {"---", "O"}, {".--.", "P"},
        {"--.-", "Q"}, {".-.", "R"}, {"...", "S"}, {"-", "T"},
        {"..-", "U"}, {"...-", "V"}, {".--", "W"}, {"-..-", "X"},
        {"-.--", "Y"}, {"--..", "Z"},
        {".----", "1"}, {"..---", "2"}, {"...--", "3"}, {"....-", "4"},
        {".....", "5"}, {"-....", "6"}, {"--...", "7"}, {"---..", "8"},
        {"----.", "9"}, {"-----", "0"},
        {"..--..", "?"}, {"-..-.", "/"}, {"-.--.", "("}, {"-.--.-", ")"},
        {"-....-", "-"}, {".-.-.-", "."},
    };
    return table;
}

} // namespace

MorseRecognizer::MorseRecognizer()
{
    reset();
}

void MorseRecognizer::reset(int startFrameIndex)
{
    m_state = State::BaselineCollecting;
    m_frameIndex = std::max(0, startFrameIndex);
    m_pendingFrame = QVector<double>(AppConstants::ChannelCount, 0.0);
    m_pendingChannels = QVector<bool>(AppConstants::ChannelCount, false);

    m_baselineSamples = QVector<QVector<double>>(AppConstants::ChannelCount);
    m_baseline = QVector<double>(AppConstants::ChannelCount, 0.0);
    m_noiseStd = QVector<double>(AppConstants::ChannelCount, 1.0);
    m_rawHistory = QVector<QQueue<double>>(AppConstants::ChannelCount);
    m_smoothedHistory = QVector<QVector<double>>(AppConstants::ChannelCount);
    m_baselineHistory = QVector<QVector<double>>(AppConstants::ChannelCount);
    m_thresholdHistory = QVector<QVector<double>>(AppConstants::ChannelCount);
    m_lastPeakSample = QVector<int>(AppConstants::ChannelCount, std::numeric_limits<int>::min() / 2);
    m_peakArmed = QVector<bool>(AppConstants::ChannelCount, true);

    m_currentCluster.clear();
    m_recognizedEvents.clear();
    m_committedText.clear();
    m_currentSymbols.clear();
    m_currentCharacter.clear();
    m_lastEventSample = -1;
    m_lastEventDescription.clear();
    m_wordSpacePending = false;
}

void MorseRecognizer::updatePoint(int channel, double value)
{
    if (channel < 0 || channel >= AppConstants::ChannelCount) {
        return;
    }

    m_pendingFrame[channel] = value;
    m_pendingChannels[channel] = true;

    // Process only complete physical frames; otherwise CH1 and CH2 peaks could
    // be compared with different timestamps.
    if (std::any_of(m_pendingChannels.cbegin(), m_pendingChannels.cend(), [](bool ready) { return !ready; })) {
        return;
    }

    const QVector<double> frame = m_pendingFrame;
    std::fill(m_pendingChannels.begin(), m_pendingChannels.end(), false);
    processFrame(frame);
}

MorseSnapshot MorseRecognizer::snapshot() const
{
    MorseSnapshot data;
    data.state = stateName(m_state);
    data.baselineProgress = m_baselineSamples.isEmpty() ? 0 : m_baselineSamples[0].size();
    data.baselineTarget = AppConstants::BaselineSamples;
    data.baselines = m_baseline;
    data.noiseStdValues = m_noiseStd;
    data.thresholds.reserve(AppConstants::ChannelCount);
    for (int channel = 0; channel < AppConstants::ChannelCount; ++channel) {
        data.thresholds.append(m_baseline[channel] + m_settings.thresholdSigma * m_noiseStd[channel]);
    }
    data.committedText = m_committedText;
    data.currentSequence = m_currentSymbols.join("");
    data.currentCharacter = m_currentCharacter;
    data.displayText = m_committedText;
    data.lastEventDescription = m_lastEventDescription;
    data.events = m_recognizedEvents;
    return data;
}

void MorseRecognizer::setSettings(const RecognitionSettings &settings)
{
    m_settings.thresholdSigma = std::max(0.1, settings.thresholdSigma);
    m_settings.minPeakDelta = std::max(0.0, settings.minPeakDelta);
    m_settings.peakProminence = std::max(0.0, settings.peakProminence);
    m_settings.peakRearmDelta = std::max(0.0, settings.peakRearmDelta);
}

RecognitionSettings MorseRecognizer::settings() const
{
    return m_settings;
}

void MorseRecognizer::processFrame(const QVector<double> &frame)
{
    if (m_state == State::BaselineCollecting) {
        // Baseline is collected while the hand is still. It defines both the
        // resting voltage and the noise floor for each channel.
        for (int channel = 0; channel < AppConstants::ChannelCount; ++channel) {
            m_baselineSamples[channel].append(frame[channel]);
        }
        ++m_frameIndex;

        if (m_baselineSamples[0].size() >= AppConstants::BaselineSamples) {
            finishBaseline();
        }
        return;
    }

    for (int channel = 0; channel < AppConstants::ChannelCount; ++channel) {
        bool hasCandidate = false;
        const PeakCandidate candidate = updateChannel(channel, frame[channel], &hasCandidate);
        if (hasCandidate) {
            addCandidate(candidate);
        }
    }

    finalizeOldClusterIfNeeded();
    commitCurrentLetterIfTimeout();
    commitWordSpaceIfTimeout();
    ++m_frameIndex;
}

void MorseRecognizer::finishBaseline()
{
    for (int channel = 0; channel < AppConstants::ChannelCount; ++channel) {
        const QVector<double> samples = m_baselineSamples[channel];
        // Use median + MAD instead of mean + standard deviation. If the user
        // clicks baseline reset and accidentally moves during the 300 frames,
        // a few press peaks will not inflate the noise estimate and make the
        // recognizer insensitive.
        m_baseline[channel] = median(samples);
        m_noiseStd[channel] = std::max(robustNoiseStd(samples, m_baseline[channel]), 0.2);
        m_rawHistory[channel].clear();
        m_smoothedHistory[channel].clear();
        m_baselineHistory[channel].clear();
        m_thresholdHistory[channel].clear();
        m_peakArmed[channel] = true;
    }

    m_state = State::Running;
}

MorseRecognizer::PeakCandidate MorseRecognizer::updateChannel(int channel, double rawValue, bool *hasCandidate)
{
    QQueue<double> &rawHistory = m_rawHistory[channel];
    rawHistory.enqueue(rawValue);
    while (rawHistory.size() > 3) {
        rawHistory.dequeue();
    }

    QVector<double> rawValues;
    rawValues.reserve(rawHistory.size());
    for (double value : rawHistory) {
        rawValues.append(value);
    }

    // A 3-point median filter removes isolated spikes while preserving the
    // short press peaks used as Morse input.
    const double smoothed = median(rawValues);
    const double previousBaseline = m_baseline[channel];
    const double noise = m_noiseStd[channel];
    const double upper = previousBaseline + m_settings.thresholdSigma * noise;
    const double lower = previousBaseline - m_settings.thresholdSigma * noise;

    if (smoothed >= lower && smoothed <= upper) {
        // Update baseline only when the signal stays inside the quiet band;
        // active presses must not drag the baseline upward.
        m_baseline[channel] = AppConstants::BaselineEmaAlpha * previousBaseline
                              + (1.0 - AppConstants::BaselineEmaAlpha) * smoothed;
    }

    const double threshold = m_baseline[channel] + m_settings.thresholdSigma * noise;
    m_smoothedHistory[channel].append(smoothed);
    m_baselineHistory[channel].append(m_baseline[channel]);
    m_thresholdHistory[channel].append(threshold);

    const double rearmMargin = std::max(AppConstants::PeakRearmSigma * noise, m_settings.peakRearmDelta);
    const double rearmLevel = m_baseline[channel] + rearmMargin;
    if (smoothed <= rearmLevel) {
        // Rearming forces the signal to come back close to baseline before the
        // next peak can be detected, preventing one wide pulse from double-hit.
        m_peakArmed[channel] = true;
    }

    return detectConfirmedPeak(channel, hasCandidate);
}

MorseRecognizer::PeakCandidate MorseRecognizer::detectConfirmedPeak(int channel, bool *hasCandidate)
{
    *hasCandidate = false;

    const QVector<double> &values = m_smoothedHistory[channel];
    const QVector<double> &thresholds = m_thresholdHistory[channel];
    const QVector<double> &baselines = m_baselineHistory[channel];
    if (values.size() < 3 || !m_peakArmed[channel]) {
        return {};
    }

    const int center = values.size() - 2;
    const int peakSample = m_frameIndex - 1;
    if (peakSample - m_lastPeakSample[channel] < AppConstants::PeakDistanceSamples) {
        return {};
    }

    const double value = values[center];
    // A confirmed peak must pass four gates: adaptive threshold, local maximum,
    // local prominence, and minimum distance from baseline.
    if (value <= thresholds[center]) {
        return {};
    }
    if (value < values[center - 1] || value < values[center + 1]) {
        return {};
    }

    const int leftStart = std::max(0, center - 20);
    double localMin = values[leftStart];
    for (int i = leftStart + 1; i <= center + 1; ++i) {
        localMin = std::min(localMin, values[i]);
    }
    if (value - localMin < m_settings.peakProminence) {
        return {};
    }

    const double delta = value - baselines[center];
    if (delta < m_settings.minPeakDelta) {
        return {};
    }

    m_lastPeakSample[channel] = peakSample;
    m_peakArmed[channel] = false;

    PeakCandidate candidate;
    candidate.channel = channel;
    candidate.displayChannel = channel + 1;
    candidate.symbol = symbolForChannel(channel);
    candidate.peakSample = peakSample;
    candidate.delta = delta;
    candidate.value = value;
    *hasCandidate = true;
    return candidate;
}

void MorseRecognizer::addCandidate(const PeakCandidate &candidate)
{
    if (m_currentCluster.isEmpty()) {
        m_currentCluster.append(candidate);
        return;
    }

    if (candidate.peakSample - m_currentCluster.constLast().peakSample <= AppConstants::CrosstalkWindowSamples) {
        // Nearby CH1/CH2 peaks are treated as crosstalk from the same gesture.
        // The strongest candidate wins when the cluster is finalized.
        m_currentCluster.append(candidate);
        return;
    }

    finalizeCluster();
    m_currentCluster.append(candidate);
}

void MorseRecognizer::finalizeOldClusterIfNeeded()
{
    if (m_currentCluster.isEmpty()) {
        return;
    }

    if (m_frameIndex - m_currentCluster.constLast().peakSample > AppConstants::CrosstalkWindowSamples) {
        finalizeCluster();
    }
}

void MorseRecognizer::finalizeCluster()
{
    if (m_currentCluster.isEmpty()) {
        return;
    }

    const auto strongest = std::max_element(
        m_currentCluster.cbegin(),
        m_currentCluster.cend(),
        [](const PeakCandidate &left, const PeakCandidate &right) {
            return left.delta < right.delta;
        });

    const PeakCandidate event = *strongest;
    m_currentCluster.clear();
    appendSymbol(event);
}

void MorseRecognizer::appendSymbol(const PeakCandidate &event)
{
    m_currentSymbols.append(event.symbol);
    m_currentCharacter = decodeMorse(m_currentSymbols.join(""));
    m_lastEventSample = event.peakSample;
    m_wordSpacePending = false;

    MorseEvent recognized;
    recognized.channel = event.channel;
    recognized.displayChannel = event.displayChannel;
    recognized.symbol = event.symbol;
    recognized.peakSample = event.peakSample;
    recognized.delta = event.delta;
    recognized.value = event.value;
    recognized.sequence = m_currentSymbols.join("");
    recognized.character = m_currentCharacter.isEmpty() ? "?" : m_currentCharacter;
    m_recognizedEvents.append(recognized);
    while (m_recognizedEvents.size() > 500) {
        m_recognizedEvents.removeFirst();
    }

    m_lastEventDescription = QString("CH%1 %2 -> %3 (候选: %4)")
                                 .arg(event.displayChannel)
                                 .arg(event.symbol)
                                 .arg(recognized.sequence)
                                 .arg(recognized.character);
}

void MorseRecognizer::commitCurrentLetterIfTimeout()
{
    if (m_currentSymbols.isEmpty() || m_lastEventSample < 0) {
        return;
    }

    if (m_frameIndex - m_lastEventSample > AppConstants::LetterEndGapSamples) {
        // A pause after a symbol sequence commits the current Morse letter.
        commitCurrentLetter();
    }
}

void MorseRecognizer::commitWordSpaceIfTimeout()
{
    if (m_lastEventSample < 0 || m_wordSpacePending) {
        return;
    }

    if (m_frameIndex - m_lastEventSample > AppConstants::WordEndGapSamples) {
        if (!m_committedText.isEmpty() && !m_committedText.endsWith(' ')) {
            // A longer pause inserts one word separator after the letter has
            // already been committed.
            m_committedText += ' ';
            m_wordSpacePending = true;
        }
    }
}

void MorseRecognizer::commitCurrentLetter()
{
    if (m_currentSymbols.isEmpty()) {
        return;
    }

    const QString sequence = m_currentSymbols.join("");
    const QString decoded = decodeMorse(sequence);
    m_committedText += decoded.isEmpty() ? "?" : decoded;
    m_currentSymbols.clear();
    m_currentCharacter.clear();
}

QString MorseRecognizer::stateName(State state)
{
    return state == State::BaselineCollecting ? "BASELINE_COLLECTING" : "RUNNING";
}

QString MorseRecognizer::symbolForChannel(int channel)
{
    return channel == 0 ? "." : "-";
}

QString MorseRecognizer::decodeMorse(const QString &sequence)
{
    return morseTable().value(sequence);
}

double MorseRecognizer::mean(const QVector<double> &values)
{
    if (values.isEmpty()) {
        return 0.0;
    }

    double sum = 0.0;
    for (double value : values) {
        sum += value;
    }
    return sum / values.size();
}

double MorseRecognizer::standardDeviation(const QVector<double> &values)
{
    if (values.isEmpty()) {
        return 0.0;
    }

    const double avg = mean(values);
    double variance = 0.0;
    for (double value : values) {
        const double diff = value - avg;
        variance += diff * diff;
    }
    return std::sqrt(variance / values.size());
}

double MorseRecognizer::robustNoiseStd(const QVector<double> &values, double center)
{
    if (values.isEmpty()) {
        return 0.0;
    }

    QVector<double> absoluteDeviations;
    absoluteDeviations.reserve(values.size());
    for (double value : values) {
        absoluteDeviations.append(std::abs(value - center));
    }

    // 1.4826 converts median absolute deviation to a standard-deviation-like
    // value for normally distributed noise.
    return 1.4826 * median(absoluteDeviations);
}

double MorseRecognizer::median(QVector<double> values)
{
    if (values.isEmpty()) {
        return 0.0;
    }

    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}
