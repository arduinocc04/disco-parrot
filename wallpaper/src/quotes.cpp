#include "quotes.h"

#include <QCryptographicHash>
#include <QFile>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>

namespace disco {
namespace {

constexpr const char *kSubmoduleHint = "run: git submodule update --init --recursive";

QString stripWrappingQuotes(QString text)
{
    text = text.trimmed();
    while (text.size() >= 2) {
        const QChar quote = text.front();
        if ((quote != QLatin1Char('"') && quote != QLatin1Char('\'')) || text.back() != quote) {
            break;
        }
        if (text.mid(1, text.size() - 2).contains(quote)) {
            break;
        }
        text = text.mid(1, text.size() - 2).trimmed();
    }
    return text;
}

QString speakerAlias(const QString &actor)
{
    static const QHash<QString, QString> aliases = {
        {QStringLiteral("Perception (Sight)"), QStringLiteral("Perception")},
        {QStringLiteral("Perception (Hearing)"), QStringLiteral("Perception")},
        {QStringLiteral("Perception (Smell)"), QStringLiteral("Perception")},
        {QStringLiteral("Perception (Taste)"), QStringLiteral("Perception")},
        {QStringLiteral("Klaasje (Miss Oranje Disco Dancer)"), QStringLiteral("Klaasje")},
        {QStringLiteral("Cindy the SKULL"), QStringLiteral("Cindy the Skull")},
        {QStringLiteral("Door, Room #3"), QStringLiteral("Door, Apartment #28")},
    };
    return aliases.value(actor, actor);
}

QString joinQuoteSegments(const QStringList &segments)
{
    static const QRegularExpression whitespace(QStringLiteral("\\s+"));
    QString result;
    for (const QString &rawSegment : segments) {
        QString segment = rawSegment;
        segment.replace(whitespace, QStringLiteral(" "));
        segment = stripWrappingQuotes(segment.trimmed());
        if (segment.isEmpty()) {
            continue;
        }
        if (result.isEmpty()) {
            result = segment;
            continue;
        }
        if (result.endsWith(QLatin1Char(',')) && segment.front().isUpper()) {
            result.chop(1);
            result += QLatin1Char('.');
        }
        result += QLatin1Char(' ') + segment;
    }
    return result;
}

int indexForPeriod(int count, const QString &period, qint64 ordinal)
{
    if (count <= 1) {
        return 0;
    }
    const QByteArray digest = QCryptographicHash::hash(period.toUtf8(), QCryptographicHash::Sha256);
    quint64 value = 0;
    for (int i = 0; i < 8; ++i) {
        value = (value << 8) | static_cast<quint8>(digest.at(i));
    }
    const int split = count / 2;
    if (((ordinal % 2) + 2) % 2 == 0) {
        return static_cast<int>(value % static_cast<quint64>(split));
    }
    return split + static_cast<int>(value % static_cast<quint64>(count - split));
}

} // namespace

QString extractQuoteText(const QString &raw)
{
    static const QRegularExpression dashPattern(QStringLiteral("(?<=\\s)--+(?=\\s)"));
    static const QRegularExpression spaces(QStringLiteral("[ \\t]+"));
    static const QRegularExpression newlineSpaces(QStringLiteral(" *\\n *"));
    static const QRegularExpression quotedPattern(QStringLiteral("\"([^\"]*)\""),
                                                   QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression spaceBeforePunctuation(
        QStringLiteral("\\s+([,.!?;:])"));
    static const QRegularExpression punctuationAfterExclamation(
        QStringLiteral("([!?])\\."));

    const QString emDash = QStringLiteral("—");
    QString text = raw;
    text.replace(QChar(0x00a0), QLatin1Char(' '));
    text.replace(QChar(0x2019), QLatin1Char('\''));
    text.replace(QChar(0x2018), QLatin1Char('\''));
    text.replace(QChar(0x201c), QLatin1Char('"'));
    text.replace(QChar(0x201d), QLatin1Char('"'));
    text.replace(dashPattern, emDash);
    text.replace(QStringLiteral("--"), emDash);
    text.remove(QLatin1Char('*'));
    text.replace(spaces, QStringLiteral(" "));
    text.replace(newlineSpaces, QStringLiteral("\n"));
    text = text.trimmed();

    QStringList segments;
    QRegularExpressionMatchIterator iterator = quotedPattern.globalMatch(text);
    while (iterator.hasNext()) {
        segments.append(iterator.next().captured(1));
    }
    if (!segments.isEmpty()) {
        const QString joined = joinQuoteSegments(segments);
        if (!joined.isEmpty()) {
            text = joined;
        }
    }

    text = stripWrappingQuotes(text);
    text.replace(spaceBeforePunctuation, QStringLiteral("\\1"));
    text.replace(punctuationAfterExclamation, QStringLiteral("\\1"));
    text.replace(spaces, QStringLiteral(" "));
    text.replace(newlineSpaces, QStringLiteral("\n"));
    return text.trimmed();
}

bool loadQuotes(const QString &dbPath, QList<Quote> *quotes, QString *error)
{
    if (!QFile::exists(dbPath)) {
        *error = QStringLiteral("%1: Elysia dialogue database not found; %2")
                     .arg(dbPath, QString::fromLatin1(kSubmoduleHint));
        return false;
    }

    if (!QSqlDatabase::isDriverAvailable(QStringLiteral("QSQLITE"))) {
        *error = QStringLiteral("Qt SQLite driver (QSQLITE) is not available");
        return false;
    }

    const QString connectionName =
        QStringLiteral("disco-parrot-wallpaper-")
        + QUuid::createUuid().toString(QUuid::WithoutBraces);
    QList<Quote> result;
    bool ok = false;
    QString detail;

    {
        QSqlDatabase database =
            QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        database.setDatabaseName(dbPath);
        if (!database.open()) {
            detail = QStringLiteral("%1: cannot open Elysia dialogue database: %2")
                         .arg(dbPath, database.lastError().text());
        } else {
            ok = true;
            QSqlQuery query(database);
            if (!query.exec(QStringLiteral(
                    "SELECT d.conversationid, d.id, a.name, d.dialoguetext "
                    "FROM dentries d "
                    "JOIN actors a ON a.id = d.actor "
                    "WHERE d.dialoguetext IS NOT NULL "
                    "AND d.dialoguetext != '0' "
                    "AND TRIM(d.dialoguetext) != '' "
                    "ORDER BY d.conversationid, d.id"))) {
                detail = QStringLiteral("%1: database query failed: %2")
                             .arg(dbPath, query.lastError().text());
                ok = false;
            } else {
                QSet<QString> seen;
                while (query.next()) {
                    const QString text = extractQuoteText(query.value(3).toString());
                    if (text.isEmpty()) {
                        continue;
                    }
                    const QString speaker = speakerAlias(query.value(2).toString());
                    const QString dedupeKey = speaker + QChar(0x1f) + text;
                    if (seen.contains(dedupeKey)) {
                        continue;
                    }
                    seen.insert(dedupeKey);
                    result.append({
                        speaker,
                        text,
                        QStringLiteral("%1:%2")
                            .arg(query.value(0).toInt())
                            .arg(query.value(1).toInt()),
                    });
                }
            }
            database.close();
        }
    }
    QSqlDatabase::removeDatabase(connectionName);

    if (!ok) {
        *error = detail;
        return false;
    }
    if (result.isEmpty()) {
        *error = QStringLiteral("%1: no quotes loaded").arg(dbPath);
        return false;
    }
    *quotes = result;
    return true;
}

QString quoteIdKey(const QString &id)
{
    QString key = id.trimmed();
    if (key.startsWith(QStringLiteral("elysia:"))) {
        key.remove(0, 7);
    }
    return key;
}

QString speakerKey(const QString &name)
{
    return name.simplified().toCaseFolded();
}

QList<Quote> filterQuotes(const QList<Quote> &quotes,
                          const QStringList &allowedSpeakers,
                          const QStringList &allowedQuoteIds,
                          QStringList *unmatchedSpeakers,
                          QStringList *unmatchedQuoteIds)
{
    QSet<QString> allowed;
    for (const QString &name : allowedSpeakers) {
        const QString key = speakerKey(name);
        if (!key.isEmpty()) {
            allowed.insert(key);
        }
    }
    if (unmatchedSpeakers) {
        unmatchedSpeakers->clear();
    }
    if (!allowed.isEmpty() && unmatchedSpeakers) {
        QSet<QString> availableSpeakers;
        for (const Quote &quote : quotes) {
            availableSpeakers.insert(speakerKey(quote.speaker));
        }
        for (const QString &name : allowedSpeakers) {
            const QString key = speakerKey(name);
            if (!key.isEmpty() && !availableSpeakers.contains(key)
                && !unmatchedSpeakers->contains(name)) {
                unmatchedSpeakers->append(name);
            }
        }
    }

    QSet<QString> allowedIds;
    for (const QString &id : allowedQuoteIds) {
        const QString key = quoteIdKey(id);
        if (!key.isEmpty()) {
            allowedIds.insert(key);
        }
    }
    if (unmatchedQuoteIds) {
        unmatchedQuoteIds->clear();
    }
    if (!allowedIds.isEmpty() && unmatchedQuoteIds) {
        QSet<QString> availableIds;
        for (const Quote &quote : quotes) {
            availableIds.insert(quoteIdKey(quote.sourceId));
        }
        for (const QString &id : allowedQuoteIds) {
            const QString key = quoteIdKey(id);
            if (!key.isEmpty() && !availableIds.contains(key)
                && !unmatchedQuoteIds->contains(id)) {
                unmatchedQuoteIds->append(id);
            }
        }
    }

    if (allowed.isEmpty() && allowedIds.isEmpty()) {
        return quotes;
    }

    QList<Quote> selected;
    for (const Quote &quote : quotes) {
        const bool speakerMatches = allowed.isEmpty()
                                    || allowed.contains(speakerKey(quote.speaker));
        if (!speakerMatches) {
            continue;
        }
        const bool idMatches = allowedIds.isEmpty()
                               || allowedIds.contains(quoteIdKey(quote.sourceId));
        if (idMatches) {
            selected.append(quote);
        }
    }
    return selected;
}

Quote pickQuote(const QList<Quote> &quotes, const QDate &date)
{
    Q_ASSERT(!quotes.isEmpty());
    // Match Python's date.toordinal() parity. QDate's Julian day differs by an
    // odd constant.
    return pickQuote(quotes,
                     date.toString(Qt::ISODate),
                     date.toJulianDay() - 1721425);
}

Quote pickQuote(const QList<Quote> &quotes, const QString &periodKey, qint64 ordinal)
{
    Q_ASSERT(!quotes.isEmpty());
    return quotes.at(indexForPeriod(static_cast<int>(quotes.size()), periodKey, ordinal));
}

int nextQuoteIndex(const QList<Quote> &quotes, const Quote &currentQuote)
{
    if (quotes.isEmpty()) {
        return -1;
    }
    const qsizetype currentIndex = quotes.indexOf(currentQuote);
    if (currentIndex < 0) {
        return -1;
    }
    return static_cast<int>((currentIndex + 1) % quotes.size());
}

QString formatQuote(const Quote &quote)
{
    return quote.text + QStringLiteral("\n\n— ") + quote.speaker;
}

} // namespace disco
