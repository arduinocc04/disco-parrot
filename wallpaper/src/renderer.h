#pragma once

#include "appconfig.h"
#include "quotes.h"

#include <QImage>
#include <QRectF>
#include <QSize>
#include <QString>

class QPainter;

namespace disco {

bool loadBackgroundImage(const QString &path, QImage *image, QString *error);
void paintWallpaper(QPainter &painter,
                    const QRectF &target,
                    const WallpaperSettings &settings,
                    const Quote &quote,
                    const QImage &background);
QImage renderWallpaper(const QSize &size,
                       const WallpaperSettings &settings,
                       const Quote &quote,
                       const QImage &background);

} // namespace disco
