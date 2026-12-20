#pragma once

#include "appconfig.h"
#include "quotes.h"

#include <QList>
#include <QString>

namespace disco {

int runTuiConfigurator(const AppConfig &initialConfig,
                       const QList<Quote> &allQuotes,
                       const QString &configPath,
                       QString *error);

} // namespace disco
