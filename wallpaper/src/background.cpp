#include "background.h"

#include <QCryptographicHash>
#include <QFileInfo>
#include <QImageReader>
#include <QSet>
#include <QStringList>

namespace disco {
namespace {

QString expandPath(const QString &configured, const QDir &configDir)
{
    QString path = configured.trimmed();
    if (path == QStringLiteral("~")) {
        path = QDir::homePath();
    } else if (path.startsWith(QStringLiteral("~/"))) {
        path = QDir(QDir::homePath()).filePath(path.mid(2));
    }
    if (QDir::isRelativePath(path)) {
        path = configDir.absoluteFilePath(path);
    }
    return QDir::cleanPath(path);
}

QSet<QString> supportedImageSuffixes()
{
    QSet<QString> suffixes;
    for (const QByteArray &format : QImageReader::supportedImageFormats()) {
        suffixes.insert(QString::fromLatin1(format).toLower());
    }
    return suffixes;
}

quint64 periodHash(const QString &periodKey)
{
    const QByteArray input = QByteArrayLiteral("disco-parrot-background:")
                             + periodKey.toUtf8();
    const QByteArray digest = QCryptographicHash::hash(input, QCryptographicHash::Sha256);
    quint64 value = 0;
    for (int i = 0; i < 8; ++i) {
        value = (value << 8) | static_cast<quint8>(digest.at(i));
    }
    return value;
}

QString selectDirectoryImage(const QDir &directory,
                             const QString &periodKey,
                             qint64 periodOrdinal)
{
    const QSet<QString> suffixes = supportedImageSuffixes();
    QStringList candidates;
    const QFileInfoList entries =
        directory.entryInfoList(QDir::Files | QDir::Readable, QDir::Name);
    for (const QFileInfo &entry : entries) {
        if (suffixes.contains(entry.suffix().toLower())) {
            candidates.append(entry.absoluteFilePath());
        }
    }
    if (candidates.isEmpty()) {
        return {};
    }
    if (candidates.size() == 1) {
        return candidates.first();
    }

    const int count = static_cast<int>(candidates.size());
    const int split = count / 2;
    const bool oddPeriod = ((periodOrdinal % 2) + 2) % 2 != 0;
    int index = 0;
    if (oddPeriod) {
        index = split
                + static_cast<int>(periodHash(periodKey)
                                   % static_cast<quint64>(count - split));
    } else {
        index = static_cast<int>(periodHash(periodKey) % static_cast<quint64>(split));
    }
    return candidates.at(index);
}

} // namespace

BackgroundResolution resolveBackground(const QString &configured,
                                       const QDir &configDir,
                                       const QString &periodKey,
                                       qint64 periodOrdinal)
{
    if (configured.trimmed().isEmpty()) {
        return {};
    }

    const QString path = expandPath(configured, configDir);
    const QFileInfo info(path);
    if (!info.exists()) {
        return {
            {},
            QStringLiteral("background path does not exist: %1; using the built-in backdrop")
                .arg(QDir::toNativeSeparators(path)),
        };
    }
    if (info.isDir()) {
        const QString selected =
            selectDirectoryImage(QDir(path), periodKey, periodOrdinal);
        if (selected.isEmpty()) {
            return {
                {},
                QStringLiteral(
                    "background directory contains no readable supported images: %1; "
                    "using the built-in backdrop")
                    .arg(QDir::toNativeSeparators(path)),
            };
        }
        return {selected, {}};
    }
    if (!info.isFile() || !info.isReadable()) {
        return {
            {},
            QStringLiteral("background file is not readable: %1; using the built-in backdrop")
                .arg(QDir::toNativeSeparators(path)),
        };
    }
    return {path, {}};
}

BackgroundResolution resolveBackground(const QString &configured,
                                       const QDir &configDir,
                                       const QDate &date)
{
    return resolveBackground(configured,
                             configDir,
                             date.toString(Qt::ISODate),
                             date.toJulianDay());
}

} // namespace disco
