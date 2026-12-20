#include "log.h"

#include <QByteArray>

#include <cstdio>

namespace disco {
namespace {

void writeLine(const QByteArray &line, FILE *stream)
{
    std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stream);
    std::fflush(stream);
}

} // namespace

void logInfo(const QString &message)
{
    writeLine(QByteArrayLiteral("disco-parrot-wallpaper: ") + message.toUtf8() + '\n', stderr);
}

void logWarning(const QString &message)
{
    writeLine(QByteArrayLiteral("disco-parrot-wallpaper: warning: ") + message.toUtf8() + '\n',
              stderr);
}

void logError(const QString &message)
{
    writeLine(QByteArrayLiteral("disco-parrot-wallpaper: ") + message.toUtf8() + '\n', stderr);
}

} // namespace disco
