#include "datalogger.h"

#include "appconstants.h"

#include <QDateTime>
#include <QDir>
#include <QtGlobal>

#include <utility>

DataLogger::DataLogger(QString dataDirectory)
    : m_dataDirectory(std::move(dataDirectory))
{
}

DataLogger::~DataLogger()
{
    close();
}

bool DataLogger::startNewFile()
{
    close();

    // Keep raw session data beside the executable so field experiments can be
    // copied as one folder without searching user-specific locations.
    QDir dir(m_dataDirectory);
    if (!dir.exists() && !dir.mkpath(".")) {
        m_lastError = QString("无法创建数据目录: %1").arg(m_dataDirectory);
        return false;
    }

    m_currentFilePath = makeFilePath();
    m_file.setFileName(m_currentFilePath);
    if (!m_file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
        m_lastError = QString("无法创建 CSV 文件: %1").arg(m_file.errorString());
        return false;
    }

    m_stream.setDevice(&m_file);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    m_stream.setEncoding(QStringConverter::Utf8);
#else
    m_stream.setCodec("UTF-8");
#endif
    m_stream << "timestamp_dev_us,channel,voltage_mv,time_str\n";
    m_stream.flush();
    m_batchCounter = 0;
    m_lastError.clear();
    return true;
}

void DataLogger::saveSamples(const QVector<SensorSample> &samples)
{
    if (!m_file.isOpen() && !startNewFile()) {
        return;
    }

    const QString timeText = QDateTime::currentDateTime().toString("HH:mm:ss.zzz");
    for (const SensorSample &sample : samples) {
        m_stream << sample.deviceTimestampUs << ','
                 << sample.channel + 1 << ','
                 << sample.voltageMv << ','
                 << timeText << '\n';
    }

    ++m_batchCounter;
    if (m_batchCounter >= AppConstants::CsvSaveInterval) {
        // Batch flushing limits disk IO while still keeping recent data safe
        // during long-running acquisition.
        m_stream.flush();
        m_file.flush();
        m_batchCounter = 0;
    }
}

void DataLogger::close()
{
    if (!m_file.isOpen()) {
        return;
    }

    m_stream.flush();
    m_file.flush();
    m_file.close();
    m_stream.setDevice(nullptr);
}

QString DataLogger::currentFilePath() const
{
    return m_currentFilePath;
}

QString DataLogger::lastError() const
{
    return m_lastError;
}

QString DataLogger::makeFilePath() const
{
    const QString fileName = QString("morse_data_%1.csv")
                                 .arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss"));
    return QDir(m_dataDirectory).filePath(fileName);
}
