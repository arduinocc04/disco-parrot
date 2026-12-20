#pragma once

#include "quotes.h"

#include <QByteArray>
#include <QHash>
#include <QLocalServer>
#include <QObject>
#include <QString>

#include <functional>

class QLocalSocket;
class QJsonObject;

namespace disco {

class ControlServer final : public QObject {
public:
    using NextHandler = std::function<bool(Quote *nextQuote, QString *error)>;

    explicit ControlServer(QObject *parent = nullptr);
    ~ControlServer() override;

    void setNextHandler(NextHandler handler);
    bool start(const QString &socketPath, QString *error);
    void stop();
    QString socketPath() const;

private:
    void acceptConnections();
    void readFromSocket(QLocalSocket *socket);
    void processRequest(QLocalSocket *socket, const QByteArray &request);
    void sendResponse(QLocalSocket *socket, const QJsonObject &response);
    void sendError(QLocalSocket *socket, const QString &message);

    QLocalServer m_server;
    QString m_socketPath;
    QHash<QLocalSocket *, QByteArray> m_buffers;
    NextHandler m_nextHandler;
};

bool requestNextQuote(const QString &socketPath, Quote *quote, QString *error);

} // namespace disco
