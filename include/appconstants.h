#ifndef APPCONSTANTS_H
#define APPCONSTANTS_H

#include <QtGlobal>

namespace AppConstants {

// Runtime and UI defaults shared by the receiver, recognizer, and plot widget.
constexpr quint16 WebSocketPort = 8765;
constexpr int CsvSaveInterval = 10;
constexpr int PlotWindowSize = 2000;
constexpr int PlotRefreshMs = 30;
constexpr int ChannelCount = 2;
constexpr int SampleRateHz = 100;

// Default recognition parameters. The user can tune the most sensitive ones
// from MainWindow without recompiling.
constexpr int BaselineSamples = 300;
constexpr double BaselineEmaAlpha = 0.95;
constexpr double ThresholdSigma = 1.8;
constexpr double MinPeakDelta = 100.0;
constexpr int PeakDistanceSamples = 20;
constexpr double PeakProminence = 2.0;
constexpr double PeakRearmSigma = 1.2;
constexpr double PeakRearmDelta = 3.0;
constexpr int CrosstalkWindowSamples = 10;

constexpr int LetterEndGapMs = 800;
constexpr int WordEndGapMs = 2200;
constexpr int LetterEndGapSamples = LetterEndGapMs * SampleRateHz / 1000;
constexpr int WordEndGapSamples = WordEndGapMs * SampleRateHz / 1000;

} // namespace AppConstants

#endif // APPCONSTANTS_H
