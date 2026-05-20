#ifndef DATALOGGER_H
#define DATALOGGER_H

#include "sensordata.h"

#include <QFile>
#include <QString>
#include <QTextStream>
#include <QVector>

class DataLogger
{
public:
    explicit DataLogger(QString dataDirectory);
    ~DataLogger();

    bool startNewFile();
    void saveSamples(const QVector<SensorSample> &samples);
    void close();

    QString currentFilePath() const;
    QString lastError() const;

private:
    QString makeFilePath() const;

    // One CSV file is opened per device session and flushed in batches to avoid
    // forcing the disk on every received packet.
    QString m_dataDirectory;
    QString m_currentFilePath;
    QString m_lastError;
    QFile m_file;
    QTextStream m_stream;
    int m_batchCounter = 0;
};

#endif // DATALOGGER_H
