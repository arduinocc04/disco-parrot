#pragma once

#include <QDate>
#include <QDateTime>
#include <QString>

#include <optional>

namespace disco {

constexpr int kMaximumIntervalMinutes = 525600;

struct PeriodInfo {
    QString key;
    qint64 ordinal = 0;
    qint64 backgroundOrdinal = 0;
    QDate displayDate;
    QDateTime start;
    QDateTime nextChange;
    bool isInterval = false;
};

std::optional<int> parseChangeTime(const QString &value, QString *error = nullptr);
QString formatChangeTime(int changeTimeSeconds);
QString formatIntervalMinutes(int intervalMinutes);
QString scheduleSummary(int changeTimeSeconds, int intervalMinutes);
QDate logicalDateFor(const QDateTime &when, int changeTimeSeconds);
QDateTime nextChangeAfter(const QDateTime &when, int changeTimeSeconds);
PeriodInfo periodFor(const QDateTime &when,
                     int changeTimeSeconds,
                     int intervalMinutes = 0);
qint64 nextRefreshDelayMs(const QDateTime &when,
                          int changeTimeSeconds,
                          qint64 maximumDelayMs = 30000,
                          int intervalMinutes = 0);

} // namespace disco
