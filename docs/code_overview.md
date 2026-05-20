# Code Overview

This document explains the main modules and the runtime data flow of the Qt
Morse recognition application.

## Directory Layout

```text
upper_computer_qt/
  include/   Public class declarations and shared data structures
  src/       C++ implementations
  ui/        Qt Designer files
  docs/      Project notes for future maintenance
```

## Runtime Data Flow

```text
Device WebSocket JSON
  -> WebSocketDataServer
  -> QVector<SensorSample>
  -> DataLogger writes CSV
  -> MainWindow appends plot cache
  -> MorseRecognizer updates online recognition state
  -> SignalPlotWidget and character log refresh on timer
```

`MainWindow` is intentionally only the coordinator. Network reception, CSV
storage, signal drawing, and Morse recognition are isolated in separate classes
so they can be modified independently.

## Module Responsibilities

`WebSocketDataServer`

- Listens on `AppConstants::WebSocketPort`.
- Implements the small WebSocket subset needed by the sensor device because
  `QtWebSockets` is not installed in the current Qt environment.
- Accepts JSON packets with `type == "data"`.
- Maps physical channel `0` to dot and physical channel `1` to dash.

`DataLogger`

- Creates one CSV file per device session in `data_records`.
- Writes `timestamp_dev_us, channel, voltage_mv, time_str`.
- Flushes in batches to reduce disk IO during acquisition.

`MorseRecognizer`

- Waits for a complete two-channel sample frame before processing.
- Collects a still baseline first.
- Uses median smoothing, adaptive thresholding, local peak checks, crosstalk
  clustering, and timeout-based letter/word commits.
- Exposes `RecognitionSettings` so thresholds can be tuned from the UI.

`SignalPlotWidget`

- Draws CH1/CH2 voltage curves using `QPainter`.
- Displays recognized peaks.
- Supports X zoom with wheel, Y zoom with Ctrl/Shift+wheel or wheel over the
  Y axis area, and double-click reset.

## Recognition Algorithm Notes

1. Baseline collection

   The first `BaselineSamples` complete frames are treated as still data. Their
   median becomes the baseline. Noise is estimated with MAD (median absolute
   deviation), which is more tolerant of occasional press peaks during baseline
   reset than a normal standard deviation.

2. Baseline tracking

   During recognition, the baseline is updated only when the smoothed value is
   inside the quiet band:

   ```text
   baseline +/- thresholdSigma * noiseStd
   ```

   This prevents an active press from pulling the baseline upward.

3. Peak detection

   A point must pass all peak gates:

   - Above adaptive threshold.
   - Local maximum among neighboring points.
   - Prominent enough compared with the local minimum.
   - Higher than baseline by at least `minPeakDelta`.
   - Far enough from the previous peak on the same channel.

4. Crosstalk suppression

   CH1 and CH2 peaks inside `CrosstalkWindowSamples` are grouped. The strongest
   peak in that group is used as the Morse symbol.

5. Letter and word commit

   A short pause commits the current symbol sequence as one character. A longer
   pause inserts a word space.

## Tuning Guide

- If nothing is recognized, lower `thresholdSigma` first, then `minPeakDelta`.
- If noise is recognized as input, raise `minPeakDelta` first, then
  `thresholdSigma`.
- If one press creates multiple symbols, raise `peakRearmDelta`.
- If weak, broad peaks are missed, lower `peakProminence`.

After changing sensor hardware or wearing position, use the UI's baseline reset
button and keep the hand still until baseline collection finishes.
