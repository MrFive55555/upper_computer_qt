#ifndef SENSORDATA_H
#define SENSORDATA_H

#include <QtGlobal>

// Normalized point used inside the Qt application. Incoming packets use
// device channel ids; WebSocketDataServer maps them to zero-based channels.
struct SensorSample
{
    qint64 deviceTimestampUs = 0;
    int channel = -1;
    double voltageMv = 0.0;
};

#endif // SENSORDATA_H
