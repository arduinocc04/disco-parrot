#pragma once

#include "appconfig.h"
#include "quotes.h"

#include <QImage>
#include <QPointer>
#include <QRasterWindow>

class QScreen;

namespace disco {

class WallpaperWindow final : public QRasterWindow {
public:
    explicit WallpaperWindow(QScreen *screen);

    void setContent(const WallpaperSettings &settings,
                    const Quote &quote,
                    const QImage &background);
    bool layerShellReady() const;
    QScreen *targetScreen() const;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QPointer<QScreen> m_screen;
    WallpaperSettings m_settings;
    Quote m_quote;
    QImage m_background;
    bool m_layerShellReady = false;
};

} // namespace disco
