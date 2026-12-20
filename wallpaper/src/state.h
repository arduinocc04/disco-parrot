#pragma once

#include "quotes.h"

#include <QDate>
#include <QList>
#include <QString>

namespace disco {

struct QuoteOverride {
    QDate logicalDate;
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
                             const QDate &periodDate,
                             QuoteOverride *quoteOverride,
                             Quote *selectedQuote,
                             QString *warning = nullptr);

} // namespace disco
