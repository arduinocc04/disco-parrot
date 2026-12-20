#pragma once

#include "quotes.h"

#include <QList>
#include <QString>

namespace disco {

struct QuoteOverride {
    QString periodKey;
    int quoteIndex = -1;
    QString speaker;
    QString text;

    bool isValid() const;
};

QString defaultStateFilePath();
QString defaultSocketPath();

bool loadQuoteOverride(const QString &path, QuoteOverride *quoteOverride, QString *error);
bool saveQuoteOverride(const QString &path,
                       const QuoteOverride &quoteOverride,
                       QString *error);
bool clearQuoteOverride(const QString &path, QString *error = nullptr);

void selectQuoteWithOverride(const QString &statePath,
                             const QList<Quote> &eligibleQuotes,
                             const QString &periodKey,
                             qint64 periodOrdinal,
                             QuoteOverride *quoteOverride,
                             Quote *selectedQuote,
                             QString *warning = nullptr);

} // namespace disco
