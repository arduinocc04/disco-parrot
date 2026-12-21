#include "appconfig.h"

#include "schedule.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QSaveFile>

#include <cmath>

namespace disco {
namespace {

QString alignmentName(TextAlignment alignment)
{
    switch (alignment) {
    case TextAlignment::Left:
        return QStringLiteral("left");
    case TextAlignment::Right:
        return QStringLiteral("right");
    case TextAlignment::Center:
        break;
    }
    return QStringLiteral("center");
}

bool readString(const QJsonObject &object,
                const QString &key,
                const QString &path,
                QString *out,
                QString *error)
{
    const QJsonValue value = object.value(key);
    if (!value.isString()) {
        *error = QStringLiteral("%1 must be a string").arg(path);
        return false;
    }
    *out = value.toString();
    return true;
}

bool readStringList(const QJsonObject &object,
                    const QString &key,
                    const QString &path,
                    QStringList *out,
                    QString *error)
{
    const QJsonValue value = object.value(key);
    if (!value.isArray()) {
        *error = QStringLiteral("%1 must be a list of strings").arg(path);
        return false;
    }

    QStringList result;
    const QJsonArray array = value.toArray();
    for (qsizetype i = 0; i < array.size(); ++i) {
        if (!array.at(i).isString()) {
            *error = QStringLiteral("%1[%2] must be a string").arg(path).arg(i);
            return false;
        }
        result.append(array.at(i).toString());
    }
    *out = result;
    return true;
}

bool readInteger(const QJsonObject &object,
                 const QString &key,
                 const QString &path,
                 int minimum,
                 int maximum,
                 int *out,
                 QString *error)
{
    const QJsonValue value = object.value(key);
    const double number = value.toDouble(std::nan(""));
    if (!value.isDouble() || !std::isfinite(number) || std::floor(number) != number
        || number < minimum || number > maximum) {
        *error = QStringLiteral("%1 must be an integer from %2 to %3")
                     .arg(path)
                     .arg(minimum)
                     .arg(maximum);
        return false;
    }
    *out = static_cast<int>(number);
    return true;
}

bool readColor(const QJsonObject &colors,
               const QString &key,
               const QString &path,
               QColor *out,
               QString *error)
{
    QString value;
    if (!readString(colors, key, path, &value, error)) {
        return false;
    }
    const QColor color(value);
    if (!color.isValid()) {
        *error = QStringLiteral("%1 is not a valid color: %2").arg(path, value);
        return false;
    }
    *out = color;
    return true;
}

bool parseWallpaper(const QJsonObject &root, WallpaperSettings *settings, QString *error)
{
    const QJsonValue wallpaperValue = root.value(QStringLiteral("wallpaper"));
    if (wallpaperValue.isUndefined() || wallpaperValue.isNull()) {
        *settings = WallpaperSettings{};
        return true;
    }
    if (!wallpaperValue.isObject()) {
        *error = QStringLiteral("wallpaper must be a JSON object");
        return false;
    }

    const QJsonObject object = wallpaperValue.toObject();
    WallpaperSettings result;

    if (object.contains(QStringLiteral("change_time"))) {
        QString value;
        if (!readString(object,
                        QStringLiteral("change_time"),
                        QStringLiteral("wallpaper.change_time"),
                        &value,
                        error)) {
            return false;
        }
        const std::optional<int> seconds = parseChangeTime(value, error);
        if (!seconds) {
            return false;
        }
        result.changeTimeSeconds = *seconds;
    }
    if (object.contains(QStringLiteral("interval_minutes"))
        && !readInteger(object,
                        QStringLiteral("interval_minutes"),
                        QStringLiteral("wallpaper.interval_minutes"),
                        0,
                        kMaximumIntervalMinutes,
                        &result.intervalMinutes,
                        error)) {
        return false;
    }

    if (object.contains(QStringLiteral("background"))
        && !readString(object,
                       QStringLiteral("background"),
                       QStringLiteral("wallpaper.background"),
                       &result.background,
                       error)) {
        return false;
    }

    if (object.contains(QStringLiteral("monitors"))
        && !readStringList(object,
                           QStringLiteral("monitors"),
                           QStringLiteral("wallpaper.monitors"),
                           &result.monitors,
                           error)) {
        return false;
    }

    if (object.contains(QStringLiteral("overlay_opacity"))) {
        const QJsonValue value = object.value(QStringLiteral("overlay_opacity"));
        const double opacity = value.toDouble(std::nan(""));
        if (!value.isDouble() || !std::isfinite(opacity) || opacity < 0.0 || opacity > 1.0) {
            *error = QStringLiteral(
                "wallpaper.overlay_opacity must be a number from 0.0 to 1.0");
            return false;
        }
        result.overlayOpacity = opacity;
    }

    if (object.contains(QStringLiteral("font"))
        && !readString(object,
                       QStringLiteral("font"),
                       QStringLiteral("wallpaper.font"),
                       &result.quoteFontFamily,
                       error)) {
        return false;
    }
    if (object.contains(QStringLiteral("font_size"))
        && !readInteger(object,
                        QStringLiteral("font_size"),
                        QStringLiteral("wallpaper.font_size"),
                        8,
                        400,
                        &result.quoteFontSize,
                        error)) {
        return false;
    }
    if (object.contains(QStringLiteral("speaker_font"))
        && !readString(object,
                       QStringLiteral("speaker_font"),
                       QStringLiteral("wallpaper.speaker_font"),
                       &result.speakerFontFamily,
                       error)) {
        return false;
    }
    if (object.contains(QStringLiteral("speaker_font_size"))
        && !readInteger(object,
                        QStringLiteral("speaker_font_size"),
                        QStringLiteral("wallpaper.speaker_font_size"),
                        6,
                        200,
                        &result.speakerFontSize,
                        error)) {
        return false;
    }

    if (object.contains(QStringLiteral("colors"))) {
        const QJsonValue colorsValue = object.value(QStringLiteral("colors"));
        if (!colorsValue.isObject()) {
            *error = QStringLiteral("wallpaper.colors must be a JSON object");
            return false;
        }
        const QJsonObject colors = colorsValue.toObject();
        if (!readColor(colors,
                       QStringLiteral("quote"),
                       QStringLiteral("wallpaper.colors.quote"),
                       &result.quoteColor,
                       error)
            || !readColor(colors,
                          QStringLiteral("speaker"),
                          QStringLiteral("wallpaper.colors.speaker"),
                          &result.speakerColor,
                          error)) {
            return false;
        }
    }

    if (object.contains(QStringLiteral("alignment"))) {
        QString value;
        if (!readString(object,
                        QStringLiteral("alignment"),
                        QStringLiteral("wallpaper.alignment"),
                        &value,
                        error)) {
            return false;
        }
        const QString normalized = value.trimmed().toLower();
        if (normalized == QStringLiteral("left")) {
            result.alignment = TextAlignment::Left;
        } else if (normalized == QStringLiteral("center")) {
            result.alignment = TextAlignment::Center;
        } else if (normalized == QStringLiteral("right")) {
            result.alignment = TextAlignment::Right;
        } else {
            *error = QStringLiteral(
                "wallpaper.alignment must be \"left\", \"center\", or \"right\"");
            return false;
        }
    }

    *settings = result;
    return true;
}

} // namespace

QString defaultConfigFilePath()
{
    const QByteArray xdgConfigHome = qgetenv("XDG_CONFIG_HOME");
    if (!xdgConfigHome.isEmpty()) {
        const QString directory = QString::fromLocal8Bit(xdgConfigHome);
        if (QDir::isAbsolutePath(directory)) {
            return QDir(directory).filePath(QStringLiteral("disco-parrot/config.json"));
        }
    }
    return QDir(QDir::homePath())
        .filePath(QStringLiteral(".config/disco-parrot/config.json"));
}

bool parseConfigJson(const QByteArray &data, AppConfig *config, QString *error)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        *error = QStringLiteral("invalid JSON at offset %1: %2")
                     .arg(parseError.offset)
                     .arg(parseError.errorString());
        return false;
    }
    if (!document.isObject()) {
        *error = QStringLiteral("expected a JSON object");
        return false;
    }

    const QJsonObject root = document.object();
    AppConfig result;

    if (root.contains(QStringLiteral("speakers"))
        && !readStringList(root,
                           QStringLiteral("speakers"),
                           QStringLiteral("speakers"),
                           &result.speakers,
                           error)) {
        return false;
    }
    if (root.contains(QStringLiteral("quote_ids"))
        && !readStringList(root,
                           QStringLiteral("quote_ids"),
                           QStringLiteral("quote_ids"),
                           &result.quoteIds,
                           error)) {
        return false;
    }

    if (!parseWallpaper(root, &result.wallpaper, error)) {
        return false;
    }

    *config = result;
    return true;
}

bool loadConfigFile(const QString &path, AppConfig *config, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("%1: cannot read config: %2")
                     .arg(path, file.errorString());
        return false;
    }

    QString detail;
    if (!parseConfigJson(file.readAll(), config, &detail)) {
        *error = QStringLiteral("%1: %2").arg(path, detail);
        return false;
    }
    return true;
}

QJsonObject configToJson(const AppConfig &config)
{
    QJsonArray speakers;
    for (const QString &speaker : config.speakers) {
        speakers.append(speaker);
    }
    QJsonArray quoteIds;
    for (const QString &quoteId : config.quoteIds) {
        quoteIds.append(quoteId);
    }

    QJsonArray monitors;
    for (const QString &monitor : config.wallpaper.monitors) {
        monitors.append(monitor);
    }

    QJsonObject colors;
    colors.insert(QStringLiteral("quote"), config.wallpaper.quoteColor.name(QColor::HexRgb));
    colors.insert(QStringLiteral("speaker"),
                  config.wallpaper.speakerColor.name(QColor::HexRgb));

    QJsonObject wallpaper;
    wallpaper.insert(QStringLiteral("change_time"),
                     formatChangeTime(config.wallpaper.changeTimeSeconds));
    wallpaper.insert(QStringLiteral("interval_minutes"), config.wallpaper.intervalMinutes);
    wallpaper.insert(QStringLiteral("background"), config.wallpaper.background);
    wallpaper.insert(QStringLiteral("monitors"), monitors);
    wallpaper.insert(QStringLiteral("overlay_opacity"), config.wallpaper.overlayOpacity);
    wallpaper.insert(QStringLiteral("font"), config.wallpaper.quoteFontFamily);
    wallpaper.insert(QStringLiteral("font_size"), config.wallpaper.quoteFontSize);
    wallpaper.insert(QStringLiteral("speaker_font"), config.wallpaper.speakerFontFamily);
    wallpaper.insert(QStringLiteral("speaker_font_size"), config.wallpaper.speakerFontSize);
    wallpaper.insert(QStringLiteral("colors"), colors);
    wallpaper.insert(QStringLiteral("alignment"), alignmentName(config.wallpaper.alignment));

    QJsonObject root;
    root.insert(QStringLiteral("speakers"), speakers);
    root.insert(QStringLiteral("quote_ids"), quoteIds);
    root.insert(QStringLiteral("wallpaper"), wallpaper);
    return root;
}

bool saveConfigFile(const QString &path, const AppConfig &config, QString *error)
{
    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath())) {
        *error = QStringLiteral("%1: cannot create config directory").arg(info.absolutePath());
        return false;
    }

    const QByteArray data = QJsonDocument(configToJson(config)).toJson(QJsonDocument::Indented);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        *error = QStringLiteral("%1: cannot write config: %2").arg(path, file.errorString());
        return false;
    }
    if (file.write(data) != data.size() || !file.commit()) {
        *error = QStringLiteral("%1: failed to save config: %2").arg(path, file.errorString());
        return false;
    }
    return true;
}

} // namespace disco
