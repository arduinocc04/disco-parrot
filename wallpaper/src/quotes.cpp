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

bool parseNonNegativeInt(const QString &value, int *out)
{
    if (value.isEmpty()) {
        return false;
    }
    for (const QChar character : value) {
        if (!character.isDigit()) {
            return false;
        }
    }
    bool ok = false;
    const int parsed = value.toInt(&ok);
    if (!ok || parsed < 0) {
        return false;
    }
    *out = parsed;
    return true;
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

int indexForDate(int count, const QDate &date)
{
    if (count <= 1) {
        return 0;
    }
    const QString period = date.toString(Qt::ISODate);
    const QByteArray digest = QCryptographicHash::hash(period.toUtf8(), QCryptographicHash::Sha256);
    quint64 value = 0;
    for (int i = 0; i < 8; ++i) {
        value = (value << 8) | static_cast<quint8>(digest.at(i));
    }
    // Match Python's date.toordinal() parity so the notifier and wallpaper
    // choose the same quote. QDate's Julian day differs by an odd constant.
    const qint64 pythonOrdinal = date.toJulianDay() - 1721425;
    const int split = count / 2;
    if (pythonOrdinal % 2 == 0) {
        return static_cast<int>(value % static_cast<quint64>(split));
    }
    return split + static_cast<int>(value % static_cast<quint64>(count - split));
}

} // namespace

QString extractQuoteText(const QString &raw)
{
    const QString emDash = QStringLiteral("—");
    QString text = raw;
    text.replace(QChar(0x00a0), QLatin1Char(' '));
    text.replace(QChar(0x2019), QLatin1Char('\''));
    text.replace(QChar(0x2018), QLatin1Char('\''));
    text.replace(QChar(0x201c), QLatin1Char('"'));
    text.replace(QChar(0x201d), QLatin1Char('"'));
    text.replace(QRegularExpression(QStringLiteral("(?<=\\s)--+(?=\\s)")), emDash);
    text.replace(QStringLiteral("--"), emDash);
    text.remove(QLatin1Char('*'));
    text.replace(QRegularExpression(QStringLiteral("[ \\t]+")), QStringLiteral(" "));
    text.replace(QRegularExpression(QStringLiteral(" *\\n *")), QStringLiteral("\n"));
    text = text.trimmed();

    const QRegularExpression quotedPattern(QStringLiteral("\"([^\"]*)\""),
                                            QRegularExpression::DotMatchesEverythingOption);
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
    text.replace(QRegularExpression(QStringLiteral("\\s+([,.!?;:])")), QStringLiteral("\\1"));
    text.replace(QRegularExpression(QStringLiteral("([!?])\\.")), QStringLiteral("\\1"));
    text.replace(QRegularExpression(QStringLiteral("[ \\t]+")), QStringLiteral(" "));
    text.replace(QRegularExpression(QStringLiteral(" *\\n *")), QStringLiteral("\n"));
    return text.trimmed();
}

bool loadQuoteIds(const QString &path, QList<DialogueId> *ids, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        *error = QStringLiteral("%1: cannot read dialogue ids: %2").arg(path, file.errorString());
        return false;
    }

    QList<DialogueId> result;
    QSet<quint64> seen;
    qsizetype lineNumber = 0;
    while (!file.atEnd()) {
        ++lineNumber;
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
            continue;
        }

        QString value = line;
        if (value.startsWith(QStringLiteral("elysia:"))) {
            value.remove(0, 7);
        }
        const QStringList parts = value.split(QLatin1Char(':'), Qt::KeepEmptyParts);
        int conversationId = 0;
        int dialogueId = 0;
        if (parts.size() != 2 || !parseNonNegativeInt(parts.at(0), &conversationId)
            || !parseNonNegativeInt(parts.at(1), &dialogueId)) {
            *error = QStringLiteral("%1:%2: expected conversation:dialogue id, got %3")
                         .arg(path)
                         .arg(lineNumber)
                         .arg(line);
            return false;
        }

        const quint64 key = (static_cast<quint64>(static_cast<quint32>(conversationId)) << 32)
                            | static_cast<quint32>(dialogueId);
        if (!seen.contains(key)) {
            seen.insert(key);
            result.append(qMakePair(conversationId, dialogueId));
        }
    }

    if (result.isEmpty()) {
        *error = QStringLiteral("%1: no dialogue ids listed").arg(path);
        return false;
    }
    *ids = result;
    return true;
}

bool loadQuotes(const QString &dbPath,
                const QString &idsPath,
                QList<Quote> *quotes,
                QString *error)
{
    if (!QFile::exists(dbPath)) {
        *error = QStringLiteral("%1: Elysia dialogue database not found; %2")
                     .arg(dbPath, QString::fromLatin1(kSubmoduleHint));
        return false;
    }

    QList<DialogueId> ids;
    if (!loadQuoteIds(idsPath, &ids, error)) {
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
            for (const DialogueId &id : ids) {
                QSqlQuery query(database);
                query.prepare(QStringLiteral(
                    "SELECT a.name, d.dialoguetext "
                    "FROM dentries d "
                    "JOIN actors a ON a.id = d.actor "
                    "WHERE d.conversationid = ? AND d.id = ?"));
                query.addBindValue(id.first);
                query.addBindValue(id.second);
                if (!query.exec()) {
                    detail = QStringLiteral("%1: database query failed: %2")
                                 .arg(dbPath, query.lastError().text());
                    ok = false;
                    break;
                }
                if (!query.next()) {
                    detail = QStringLiteral("%1: dialogue %2:%3 not found in %4")
                                 .arg(idsPath)
                                 .arg(id.first)
                                 .arg(id.second)
                                 .arg(dbPath);
                    ok = false;
                    break;
                }

                const Quote quote{
                    speakerAlias(query.value(0).toString()),
                    extractQuoteText(query.value(1).toString()),
                };
                if (quote.text.isEmpty()) {
                    detail = QStringLiteral("%1: dialogue %2:%3 has no text")
                                 .arg(idsPath)
                                 .arg(id.first)
                                 .arg(id.second);
                    ok = false;
                    break;
                }
                result.append(quote);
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
        *error = QStringLiteral("%1: no quotes loaded").arg(idsPath);
        return false;
    }
    *quotes = result;
    return true;
}

QString speakerKey(const QString &name)
{
    return name.simplified().toCaseFolded();
}

QList<Quote> filterQuotes(const QList<Quote> &quotes,
                          const QStringList &allowedSpeakers,
                          QStringList *unmatched)
{
    QSet<QString> allowed;
    for (const QString &name : allowedSpeakers) {
        const QString key = speakerKey(name);
        if (!key.isEmpty()) {
            allowed.insert(key);
        }
    }
    if (unmatched) {
        unmatched->clear();
    }
    if (allowed.isEmpty()) {
        return quotes;
    }

    QSet<QString> available;
    for (const Quote &quote : quotes) {
        available.insert(speakerKey(quote.speaker));
    }

    if (unmatched) {
        for (const QString &name : allowedSpeakers) {
            const QString key = speakerKey(name);
            if (!key.isEmpty() && !available.contains(key) && !unmatched->contains(name)) {
                unmatched->append(name);
            }
        }
    }

    QList<Quote> selected;
    for (const Quote &quote : quotes) {
        if (allowed.contains(speakerKey(quote.speaker))) {
            selected.append(quote);
        }
    }
    return selected;
}

Quote pickQuote(const QList<Quote> &quotes, const QDate &date)
{
    Q_ASSERT(!quotes.isEmpty());
    const int count = static_cast<int>(quotes.size());
    return quotes.at(indexForDate(count, date));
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
