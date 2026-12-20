#pragma once

#include <QDate>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

namespace disco {

using DialogueId = QPair<int, int>;

struct Quote {
    QString speaker;
    QString text;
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
bool loadQuoteIds(const QString &path, QList<DialogueId> *ids, QString *error);
bool loadQuotes(const QString &dbPath,
                const QString &idsPath,
                QList<Quote> *quotes,
                QString *error);
QList<Quote> filterQuotes(const QList<Quote> &quotes,
                          const QStringList &allowedSpeakers,
                          QStringList *unmatched);
Quote pickQuote(const QList<Quote> &quotes, const QDate &date);
int nextQuoteIndex(const QList<Quote> &quotes, const Quote &currentQuote);
QString formatQuote(const Quote &quote);
QString speakerKey(const QString &name);

} // namespace disco
