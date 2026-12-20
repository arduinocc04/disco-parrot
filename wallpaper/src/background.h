#pragma once

#include <QDate>
#include <QDir>
#include <QString>

namespace disco {

struct BackgroundResolution {
    QString path;
    QString warning;
};

BackgroundResolution resolveBackground(const QString &configured,
                                       const QDir &configDir,
                                       const QDate &date);
BackgroundResolution resolveBackground(const QString &configured,
                                       const QDir &configDir,
                                       const QString &periodKey,
                                       qint64 periodOrdinal);

} // namespace disco
