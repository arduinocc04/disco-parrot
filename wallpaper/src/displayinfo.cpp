#include "displayinfo.h"

#include <wayland-client-core.h>
#include <wayland-client-protocol.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace disco {
namespace {

struct OutputState {
    wl_output *output = nullptr;
    QString name;
    QSize pixelSize;
    qreal refreshRate = 0.0;
};

struct RegistryContext {
    std::vector<std::unique_ptr<OutputState>> outputs;
};

void handleOutputGeometry(void *,
                          wl_output *,
                          int32_t,
                          int32_t,
                          int32_t,
                          int32_t,
                          int32_t,
                          const char *,
                          const char *,
                          int32_t)
{
}

void handleOutputMode(void *data,
                      wl_output *,
                      uint32_t flags,
                      int32_t width,
                      int32_t height,
                      int32_t refresh)
{
    if ((flags & WL_OUTPUT_MODE_CURRENT) == 0) {
        return;
    }
    auto *state = static_cast<OutputState *>(data);
    state->pixelSize = QSize(width, height);
    state->refreshRate = refresh > 0 ? refresh / 1000.0 : 0.0;
}

void handleOutputDone(void *, wl_output *)
{
}

void handleOutputScale(void *, wl_output *, int32_t)
{
}

void handleOutputName(void *data, wl_output *, const char *name)
{
    static_cast<OutputState *>(data)->name = QString::fromUtf8(name ? name : "");
}

void handleOutputDescription(void *, wl_output *, const char *)
{
}

const wl_output_listener kOutputListener = {
    handleOutputGeometry,
    handleOutputMode,
    handleOutputDone,
    handleOutputScale,
    handleOutputName,
    handleOutputDescription,
};

void handleRegistryGlobal(void *data,
                          wl_registry *registry,
                          uint32_t name,
                          const char *interface,
                          uint32_t version)
{
    if (std::strcmp(interface, wl_output_interface.name) != 0) {
        return;
    }

    auto *context = static_cast<RegistryContext *>(data);
    auto state = std::make_unique<OutputState>();
    const uint32_t boundVersion = std::min<uint32_t>(version, 4);
    state->output = static_cast<wl_output *>(
        wl_registry_bind(registry, name, &wl_output_interface, boundVersion));
    if (!state->output) {
        return;
    }
    wl_output_add_listener(state->output, &kOutputListener, state.get());
    context->outputs.push_back(std::move(state));
}

void handleRegistryRemove(void *, wl_registry *, uint32_t)
{
}

const wl_registry_listener kRegistryListener = {
    handleRegistryGlobal,
    handleRegistryRemove,
};

QString compactNumber(qreal value)
{
    QString text = QString::number(value, 'f', 2);
    while (text.contains(QLatin1Char('.')) && text.endsWith(QLatin1Char('0'))) {
        text.chop(1);
    }
    if (text.endsWith(QLatin1Char('.'))) {
        text.chop(1);
    }
    return text;
}

} // namespace

QHash<QString, MonitorModeInfo> queryWaylandMonitorModes()
{
    QHash<QString, MonitorModeInfo> result;
    wl_display *display = wl_display_connect(nullptr);
    if (!display) {
        return result;
    }

    wl_registry *registry = wl_display_get_registry(display);
    if (!registry) {
        wl_display_disconnect(display);
        return result;
    }

    RegistryContext context;
    if (wl_registry_add_listener(registry, &kRegistryListener, &context) != 0
        || wl_display_roundtrip(display) < 0
        || wl_display_roundtrip(display) < 0) {
        for (const auto &state : context.outputs) {
            if (state->output) {
                wl_output_destroy(state->output);
            }
        }
        wl_registry_destroy(registry);
        wl_display_disconnect(display);
        return result;
    }

    for (const auto &state : context.outputs) {
        if (!state->name.isEmpty() && state->pixelSize.width() > 0
            && state->pixelSize.height() > 0) {
            result.insert(state->name,
                          MonitorModeInfo{state->pixelSize, state->refreshRate});
        }
        if (state->output) {
            wl_output_destroy(state->output);
        }
    }
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return result;
}

QString monitorDisplayLabel(const QString &name,
                            const QSize &physicalSize,
                            qreal refreshRate)
{
    const QString displayName =
        name.trimmed().isEmpty() ? QStringLiteral("Unnamed output") : name.trimmed();
    QString label = QStringLiteral("%1 — %2×%3")
                        .arg(displayName)
                        .arg(std::max(0, physicalSize.width()))
                        .arg(std::max(0, physicalSize.height()));
    if (std::isfinite(refreshRate) && refreshRate > 0.0) {
        const qreal rounded = std::round(refreshRate);
        const QString rate = std::abs(refreshRate - rounded) < 0.05
                                 ? QString::number(rounded, 'f', 0)
                                 : compactNumber(refreshRate);
        label += QStringLiteral(" @ %1 Hz").arg(rate);
    }
    return label;
}

} // namespace disco
