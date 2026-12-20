#include "ipc.h"

#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLocalSocket>

#include <algorithm>
#include <utility>

namespace disco {
namespace {

constexpr qsizetype kMaximumMessageBytes = 64 * 1024;
constexpr int kClientTimeoutMs = 1000;
constexpr int kResponseTimeoutMs = 2000;

QByteArray nextRequest()
{
    QJsonObject object;
    object.insert(QStringLiteral("command"), QStringLiteral("next"));
    QByteArray request = QJsonDocument(object).toJson(QJsonDocument::Compact);
    request += '\n';
    return request;
}

} // namespace

ControlServer::ControlServer(QObject *parent)
    : QObject(parent)
{
    connect(&m_server, &QLocalServer::newConnection, this, [this] {
        acceptConnections();
    });
}

ControlServer::~ControlServer()
{
    stop();
}

void ControlServer::setNextHandler(NextHandler handler)
{
    m_nextHandler = std::move(handler);
}

bool ControlServer::start(const QString &socketPath, QString *error)
{
    stop();
    if (socketPath.isEmpty()) {
        *error = QStringLiteral("control socket path is empty");
        return false;
    }

    if (QFileInfo::exists(socketPath)) {
        QLocalSocket probe;
        probe.connectToServer(socketPath);
        if (probe.waitForConnected(250)) {
            probe.disconnectFromServer();
            *error = QStringLiteral("another wallpaper service is already running at %1")
                         .arg(socketPath);
            return false;
        }
        QLocalServer::removeServer(socketPath);
    }

    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server.listen(socketPath)) {
        *error = QStringLiteral("%1: cannot listen for commands: %2")
                     .arg(socketPath, m_server.errorString());
        return false;
    }
    m_socketPath = socketPath;
    return true;
}

void ControlServer::stop()
{
    if (m_server.isListening()) {
        m_server.close();
    }
    for (auto iterator = m_buffers.cbegin(); iterator != m_buffers.cend(); ++iterator) {
        QLocalSocket *socket = iterator.key();
        socket->disconnect(this);
        socket->abort();
        socket->deleteLater();
    }
    m_buffers.clear();
    if (!m_socketPath.isEmpty()) {
        QLocalServer::removeServer(m_socketPath);
        m_socketPath.clear();
    }
}

QString ControlServer::socketPath() const
{
    return m_socketPath;
}

void ControlServer::acceptConnections()
{
    while (QLocalSocket *socket = m_server.nextPendingConnection()) {
        m_buffers.insert(socket, QByteArray());
        connect(socket, &QLocalSocket::readyRead, this, [this, socket] {
            readFromSocket(socket);
        });
        connect(socket, &QLocalSocket::disconnected, this, [this, socket] {
            m_buffers.remove(socket);
            socket->deleteLater();
        });
    }
}

void ControlServer::readFromSocket(QLocalSocket *socket)
{
    auto iterator = m_buffers.find(socket);
    if (iterator == m_buffers.end()) {
        return;
    }

    QByteArray &buffer = iterator.value();
    buffer.append(socket->readAll());
    if (buffer.size() > kMaximumMessageBytes) {
        sendError(socket, QStringLiteral("command request is too large"));
        buffer.clear();
        return;
    }

    const qsizetype newline = buffer.indexOf('\n');
    if (newline < 0) {
        return;
    }
    const QByteArray request = buffer.left(newline);
    buffer.clear();
    processRequest(socket, request);
}

void ControlServer::processRequest(QLocalSocket *socket, const QByteArray &request)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(request, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        sendError(socket, QStringLiteral("invalid JSON command"));
        return;
    }

    const QString command =
        document.object().value(QStringLiteral("command")).toString();
    if (command != QStringLiteral("next")) {
        sendError(socket, QStringLiteral("unsupported command: %1").arg(command));
        return;
    }
    if (!m_nextHandler) {
        sendError(socket, QStringLiteral("the wallpaper service cannot handle next"));
        return;
    }

    Quote nextQuote;
    QString handlerError;
    if (!m_nextHandler(&nextQuote, &handlerError)) {
        sendError(socket,
                  handlerError.isEmpty()
                      ? QStringLiteral("could not advance to the next quote")
                      : handlerError);
        return;
    }

    QJsonObject response;
    response.insert(QStringLiteral("ok"), true);
    response.insert(QStringLiteral("speaker"), nextQuote.speaker);
    response.insert(QStringLiteral("text"), nextQuote.text);
    sendResponse(socket, response);
}

void ControlServer::sendResponse(QLocalSocket *socket, const QJsonObject &response)
{
    QByteArray payload = QJsonDocument(response).toJson(QJsonDocument::Compact);
    payload += '\n';
    socket->write(payload);
    socket->flush();
    socket->disconnectFromServer();
}

void ControlServer::sendError(QLocalSocket *socket, const QString &message)
{
    QJsonObject response;
    response.insert(QStringLiteral("ok"), false);
    response.insert(QStringLiteral("error"), message);
    sendResponse(socket, response);
}

bool requestNextQuote(const QString &socketPath, Quote *quote, QString *error)
{
    QLocalSocket socket;
    socket.connectToServer(socketPath);
    if (!socket.waitForConnected(kClientTimeoutMs)) {
        *error = QStringLiteral("wallpaper service is not running or cannot be reached at %1")
                     .arg(socketPath);
        return false;
    }

    const QByteArray request = nextRequest();
    if (socket.write(request) != request.size()
        || !socket.waitForBytesWritten(kClientTimeoutMs)) {
        *error = QStringLiteral("%1: failed to send next command: %2")
                     .arg(socketPath, socket.errorString());
        return false;
    }

    QByteArray response;
    QElapsedTimer timer;
    timer.start();
    while (!response.contains('\n') && timer.elapsed() < kResponseTimeoutMs) {
        if (socket.bytesAvailable() == 0) {
            const int remaining =
                std::max(1, static_cast<int>(kResponseTimeoutMs - timer.elapsed()));
            socket.waitForReadyRead(std::min(remaining, 250));
            if (socket.bytesAvailable() == 0
                && socket.state() == QLocalSocket::UnconnectedState) {
                break;
            }
        }
        response.append(socket.readAll());
        if (response.size() > kMaximumMessageBytes) {
            *error = QStringLiteral("%1: wallpaper service response is too large").arg(socketPath);
            return false;
        }
    }

    if (!response.contains('\n')) {
        *error = QStringLiteral("%1: no response from wallpaper service").arg(socketPath);
        return false;
    }

    const QByteArray line = response.left(response.indexOf('\n'));
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        *error = QStringLiteral("%1: invalid response from wallpaper service").arg(socketPath);
        return false;
    }

    const QJsonObject object = document.object();
    if (!object.value(QStringLiteral("ok")).toBool(false)) {
        const QString serviceError = object.value(QStringLiteral("error")).toString();
        *error = serviceError.isEmpty()
                     ? QStringLiteral("%1: wallpaper service rejected the command").arg(socketPath)
                     : serviceError;
        return false;
    }

    const QJsonValue speaker = object.value(QStringLiteral("speaker"));
    const QJsonValue text = object.value(QStringLiteral("text"));
    if (!speaker.isString() || !text.isString() || text.toString().isEmpty()) {
        *error = QStringLiteral("%1: wallpaper service returned an invalid quote").arg(socketPath);
        return false;
    }
    *quote = Quote{speaker.toString(), text.toString()};
    return true;
}

} // namespace disco
