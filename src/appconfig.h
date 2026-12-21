#pragma once

#include <QByteArray>
#include <QColor>
#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace disco {

enum class TextAlignment {
    Left,
    Center,
    Right,
};

struct WallpaperSettings {
    int changeTimeSeconds = 0;
    int intervalMinutes = 0;
    QString background;
    QStringList monitors;
    double overlayOpacity = 0.62;
    QString quoteFontFamily = QStringLiteral("Noto Serif");
    int quoteFontSize = 64;
    QString speakerFontFamily = QStringLiteral("Noto Sans");
    int speakerFontSize = 22;
    QColor quoteColor = QColor(QStringLiteral("#f3eee2"));
    QColor speakerColor = QColor(QStringLiteral("#d8b46a"));
    TextAlignment alignment = TextAlignment::Center;
};

struct AppConfig {
    QStringList speakers;
    QStringList quoteIds;
    WallpaperSettings wallpaper;
};

QString defaultConfigFilePath();

bool parseConfigJson(const QByteArray &data, AppConfig *config, QString *error);
bool loadConfigFile(const QString &path, AppConfig *config, QString *error);
QJsonObject configToJson(const AppConfig &config);
bool saveConfigFile(const QString &path, const AppConfig &config, QString *error);

} // namespace disco
