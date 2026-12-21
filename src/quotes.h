#pragma once

#include <QDate>
#include <QList>
#include <QString>
#include <QStringList>

#include <utility>

namespace disco {

struct Quote {
    QString speaker;
    QString text;
    QString sourceId;

    Quote() = default;
    Quote(QString speakerValue, QString textValue, QString sourceIdValue = {})
        : speaker(std::move(speakerValue))
        , text(std::move(textValue))
        , sourceId(std::move(sourceIdValue))
    {
    }
};

inline bool operator==(const Quote &left, const Quote &right)
{
    return left.speaker == right.speaker && left.text == right.text;
}

inline bool operator!=(const Quote &left, const Quote &right)
{
    return !(left == right);
}

QString extractQuoteText(const QString &raw);
bool loadQuotes(const QString &dbPath, QList<Quote> *quotes, QString *error);
QList<Quote> filterQuotes(const QList<Quote> &quotes,
                          const QStringList &allowedSpeakers,
                          const QStringList &allowedQuoteIds,
                          QStringList *unmatchedSpeakers = nullptr,
                          QStringList *unmatchedQuoteIds = nullptr);
Quote pickQuote(const QList<Quote> &quotes, const QDate &date);
Quote pickQuote(const QList<Quote> &quotes, const QString &periodKey, qint64 ordinal);
int nextQuoteIndex(const QList<Quote> &quotes, const Quote &currentQuote);
QString formatQuote(const Quote &quote);
QString speakerKey(const QString &name);
QString quoteIdKey(const QString &id);

} // namespace disco
