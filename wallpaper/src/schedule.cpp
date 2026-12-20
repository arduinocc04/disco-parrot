#include "schedule.h"

#include <QRegularExpression>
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

qint64 nextRefreshDelayMs(const QDateTime &when,
                          int changeTimeSeconds,
                          qint64 maximumDelayMs)
{
    const QDateTime next = nextChangeAfter(when, changeTimeSeconds);
    const qint64 untilChange = when.msecsTo(next);
    const qint64 safeMaximum = std::max<qint64>(1, maximumDelayMs);
    return std::clamp<qint64>(untilChange + 250, 250, safeMaximum);
}

} // namespace disco
