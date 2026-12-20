#pragma once

#include <QDate>
#include <QDateTime>
#include <QString>

#include <optional>

namespace disco {

std::optional<int> parseChangeTime(const QString &value, QString *error = nullptr);
QString formatChangeTime(int changeTimeSeconds);
QDate logicalDateFor(const QDateTime &when, int changeTimeSeconds);
QDateTime nextChangeAfter(const QDateTime &when, int changeTimeSeconds);
qint64 nextRefreshDelayMs(const QDateTime &when,
                          int changeTimeSeconds,
                          qint64 maximumDelayMs = 30000);

} // namespace disco
