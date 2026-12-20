#pragma once

#include <QHash>
#include <QSize>
#include <QString>

namespace disco {

struct MonitorModeInfo {
    QSize pixelSize;
    qreal refreshRate = 0.0;
};

QHash<QString, MonitorModeInfo> queryWaylandMonitorModes();
QString monitorDisplayLabel(const QString &name,
                            const QSize &physicalSize,
                            qreal refreshRate);

} // namespace disco
