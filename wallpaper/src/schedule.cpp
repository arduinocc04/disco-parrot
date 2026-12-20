#include "schedule.h"

#include <QRegularExpression>
#include <QStringList>
#include <QTime>
#include <QTimeZone>

#include <algorithm>

namespace disco {

std::optional<int> parseChangeTime(const QString &value, QString *error)
{
    static const QRegularExpression pattern(QStringLiteral("^([01][0-9]|2[0-3]):([0-5][0-9])$"));
    const QRegularExpressionMatch match = pattern.match(value);
    if (!match.hasMatch()) {
        if (error) {
            *error = QStringLiteral(
                "wallpaper.change_time must use 24-hour HH:MM format (for example 00:00 or 09:30)");
        }
        return std::nullopt;
    }
    return match.captured(1).toInt() * 3600 + match.captured(2).toInt() * 60;
}

QString formatChangeTime(int changeTimeSeconds)
{
    const int normalized = ((changeTimeSeconds % 86400) + 86400) % 86400;
    return QStringLiteral("%1:%2")
        .arg(normalized / 3600, 2, 10, QLatin1Char('0'))
        .arg((normalized % 3600) / 60, 2, 10, QLatin1Char('0'));
}

QString formatIntervalMinutes(int intervalMinutes)
{
    const int total = std::max(1, intervalMinutes);
    const int days = total / 1440;
    const int hours = (total % 1440) / 60;
    const int minutes = total % 60;
    QStringList parts;
    if (days > 0) {
        parts.append(QStringLiteral("%1 %2")
                         .arg(days)
                         .arg(days == 1 ? QStringLiteral("day") : QStringLiteral("days")));
    }
    if (hours > 0) {
        parts.append(QStringLiteral("%1 %2")
                         .arg(hours)
                         .arg(hours == 1 ? QStringLiteral("hour") : QStringLiteral("hours")));
    }
    if (minutes > 0) {
        parts.append(QStringLiteral("%1 %2")
                         .arg(minutes)
                         .arg(minutes == 1 ? QStringLiteral("minute")
                                           : QStringLiteral("minutes")));
    }
    return parts.join(QLatin1Char(' '));
}

QString scheduleSummary(int changeTimeSeconds, int intervalMinutes)
{
    return intervalMinutes > 0
               ? QStringLiteral("every %1").arg(formatIntervalMinutes(intervalMinutes))
               : QStringLiteral("daily at %1").arg(formatChangeTime(changeTimeSeconds));
}

QDate logicalDateFor(const QDateTime &when, int changeTimeSeconds)
{
    const int cutoverMs = std::clamp(changeTimeSeconds, 0, 86399) * 1000;
    QDate date = when.date();
    if (when.time().msecsSinceStartOfDay() < cutoverMs) {
        date = date.addDays(-1);
    }
    return date;
}

QDateTime nextChangeAfter(const QDateTime &when, int changeTimeSeconds)
{
    const int cutoverMs = std::clamp(changeTimeSeconds, 0, 86399) * 1000;
    const QTime cutoverTime = QTime::fromMSecsSinceStartOfDay(cutoverMs);
    const QTimeZone zone = when.timeZone();
    QDateTime candidate(when.date(), cutoverTime, zone);
    if (candidate <= when) {
        candidate = QDateTime(when.date().addDays(1), cutoverTime, zone);
    }
    return candidate;
}

PeriodInfo periodFor(const QDateTime &when,
                     int changeTimeSeconds,
                     int intervalMinutes)
{
    const QTimeZone zone = when.timeZone();
    if (intervalMinutes > 0) {
        const qint64 intervalSeconds = static_cast<qint64>(intervalMinutes) * 60;
        const qint64 epochSeconds = when.toSecsSinceEpoch();
        qint64 index = epochSeconds / intervalSeconds;
        if (epochSeconds < 0 && epochSeconds % intervalSeconds != 0) {
            --index;
        }
        const qint64 startSeconds = index * intervalSeconds;
        const QDateTime start = QDateTime::fromSecsSinceEpoch(startSeconds, zone);
        const QDateTime next = QDateTime::fromSecsSinceEpoch(startSeconds + intervalSeconds, zone);
        return {
            QStringLiteral("interval:%1:%2").arg(intervalMinutes).arg(index),
            index,
            index,
            start.date(),
            start,
            next,
            true,
        };
    }

    const QDate logicalDate = logicalDateFor(when, changeTimeSeconds);
    const QTime cutoverTime =
        QTime::fromMSecsSinceStartOfDay(std::clamp(changeTimeSeconds, 0, 86399) * 1000);
    return {
        logicalDate.toString(Qt::ISODate),
        logicalDate.toJulianDay() - 1721425,
        logicalDate.toJulianDay(),
        logicalDate,
        QDateTime(logicalDate, cutoverTime, zone),
        QDateTime(logicalDate.addDays(1), cutoverTime, zone),
        false,
    };
}

qint64 nextRefreshDelayMs(const QDateTime &when,
                          int changeTimeSeconds,
                          qint64 maximumDelayMs,
                          int intervalMinutes)
{
    const QDateTime next = periodFor(when, changeTimeSeconds, intervalMinutes).nextChange;
    const qint64 untilChange = when.msecsTo(next);
    const qint64 safeMaximum = std::max<qint64>(1, maximumDelayMs);
    return std::clamp<qint64>(std::max<qint64>(0, untilChange) + 250, 250, safeMaximum);
}

} // namespace disco
