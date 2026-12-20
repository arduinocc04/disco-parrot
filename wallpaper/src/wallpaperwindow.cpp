#include "wallpaperwindow.h"

#include "log.h"
#include "renderer.h"

#include <LayerShellQt/window.h>

#include <QGuiApplication>
#include <QPainter>
#include <QScreen>

namespace disco {

WallpaperWindow::WallpaperWindow(QScreen *screen)
    : QRasterWindow(nullptr)
    , m_screen(screen)
{
    setFlags(Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus
             | Qt::WindowTransparentForInput);
    setScreen(screen);

    // LayerShellQt installs an event filter here; the layer surface is created when
    // this QWindow first gets its platform surface.
    LayerShellQt::Window *layerShell = LayerShellQt::Window::get(this);
    if (!layerShell) {
        logWarning(QStringLiteral("failed to attach LayerShellQt to the wallpaper window"));
        return;
    }

    layerShell->setScope(QStringLiteral("disco-parrot-wallpaper"));
    layerShell->setLayer(LayerShellQt::Window::LayerBackground);
    LayerShellQt::Window::Anchors anchors;
    anchors.setFlag(LayerShellQt::Window::AnchorTop);
    anchors.setFlag(LayerShellQt::Window::AnchorBottom);
    anchors.setFlag(LayerShellQt::Window::AnchorLeft);
    anchors.setFlag(LayerShellQt::Window::AnchorRight);
    layerShell->setAnchors(anchors);
    layerShell->setExclusiveZone(-1);
    layerShell->setKeyboardInteractivity(
        LayerShellQt::Window::KeyboardInteractivityNone);
    layerShell->setActivateOnShow(false);
    layerShell->setCloseOnDismissed(true);
    layerShell->setWantsToBeOnActiveScreen(false);
    layerShell->setScreen(screen);
    m_layerShellReady = true;
}

void WallpaperWindow::setContent(const WallpaperSettings &settings,
                                 const Quote &quote,
                                 const QImage &background)
{
    m_settings = settings;
    m_quote = quote;
    m_background = background;
    update();
}

bool WallpaperWindow::layerShellReady() const
{
    return m_layerShellReady;
}

QScreen *WallpaperWindow::targetScreen() const
{
    return m_screen.data();
}

void WallpaperWindow::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)
    QPainter painter(this);
    paintWallpaper(painter,
                   QRectF(0.0, 0.0, width(), height()),
                   m_settings,
                   m_quote,
                   m_background);
}

} // namespace disco
