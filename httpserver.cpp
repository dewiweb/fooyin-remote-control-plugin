/*
 * Fooyin Remote Control Plugin
 * Copyright 2026, dewiweb
 *
 * Fooyin Remote Control Plugin is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Fooyin Remote Control Plugin is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Fooyin Remote Control Plugin.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#include "httpserver.h"

#include "remotecontroller.h"
#include "websocketpeer.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace {
constexpr int MaxRequestSize = 64 * 1024;

QHash<QByteArray, QByteArray> parseQuery(const QByteArray& queryString)
{
    QHash<QByteArray, QByteArray> out;
    for(const QByteArray& pair : queryString.split('&')) {
        if(pair.isEmpty()) continue;
        const qsizetype eq = pair.indexOf('=');
        const QByteArray k = eq < 0 ? pair : pair.left(eq);
        const QByteArray v = eq < 0 ? QByteArray{} : pair.mid(eq + 1);
        out[QByteArray::fromPercentEncoding(k)] = QByteArray::fromPercentEncoding(v);
    }
    return out;
}
} // namespace

HttpServer::HttpServer(RemoteController* controller, quint16 port, QObject* parent)
    : QObject{parent}
    , m_controller{controller}
{
    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection, this, &HttpServer::onNewConnection);
    if(!m_server->listen(QHostAddress::Any, port)) {
        qWarning() << "[RemoteControl] HTTP listen failed on port" << port << ":" << m_server->errorString();
        return;
    }
    qDebug() << "[RemoteControl] HTTP+WS listening on port" << port;
}

void HttpServer::onNewConnection()
{
    while(QTcpSocket* socket = m_server->nextPendingConnection()) {
        m_pending[socket] = {};
        connect(socket, &QTcpSocket::readyRead, this, [this, socket]() { onSocketReadyRead(socket); });
        connect(socket, &QTcpSocket::disconnected, this, [this, socket]() {
            m_pending.remove(socket);
            socket->deleteLater();
        });
    }
}

void HttpServer::onSocketReadyRead(QTcpSocket* socket)
{
    QByteArray& buf = m_pending[socket];
    buf += socket->readAll();
    if(buf.size() > MaxRequestSize) {
        sendError(socket, 413, "request too large");
        return;
    }

    const qsizetype headerEnd = buf.indexOf("\r\n\r\n");
    if(headerEnd < 0) {
        return; // headers incomplete
    }

    // Content-Length for POST bodies
    const QByteArray headersBlock = buf.left(headerEnd);
    int contentLength = 0;
    for(const QByteArray& line : headersBlock.split('\n')) {
        const QByteArray l = line.trimmed();
        if(l.startsWith("Content-Length:")) {
            contentLength = l.mid(15).trimmed().toInt();
        }
    }
    if(buf.size() < headerEnd + 4 + contentLength) {
        return; // body incomplete
    }

    const QByteArray raw = buf.left(headerEnd + 4 + contentLength);
    buf.remove(0, raw.size());

    bool ok = false;
    const HttpRequest req = parseRequest(raw, &ok);
    if(!ok) {
        sendError(socket, 400, "bad request");
        return;
    }

    if(req.path == "/ws") {
        upgradeToWebSocket(socket, req);
        m_pending.remove(socket); // peer owns the socket now
        return;
    }
    handleRequest(socket, req);
}

HttpServer::HttpRequest HttpServer::parseRequest(const QByteArray& raw, bool* ok)
{
    HttpRequest req;
    *ok = false;
    const qsizetype headerEnd = raw.indexOf("\r\n\r\n");
    const QList<QByteArray> lines = raw.left(headerEnd).split('\n');
    if(lines.isEmpty()) {
        return req;
    }
    const QList<QByteArray> firstLine = lines[0].trimmed().split(' ');
    if(firstLine.size() < 2) {
        return req;
    }
    req.method = firstLine[0].toUpper();

    const QByteArray target = firstLine[1];
    const qsizetype qmark = target.indexOf('?');
    req.path = QUrl::fromPercentEncoding(qmark < 0 ? target : target.left(qmark)).toUtf8();
    req.query = qmark < 0 ? QHash<QByteArray, QByteArray>{} : parseQuery(target.mid(qmark + 1));

    for(int i = 1; i < lines.size(); ++i) {
        const QByteArray line = lines[i].trimmed();
        const qsizetype colon = line.indexOf(':');
        if(colon > 0) {
            req.headers[line.left(colon).trimmed().toLower()] = line.mid(colon + 1).trimmed();
        }
    }
    req.body = raw.mid(headerEnd + 4);
    *ok = true;
    return req;
}

void HttpServer::handleRequest(QTcpSocket* socket, const HttpRequest& req)
{
    auto argsFrom = [&req]() {
        QVariantMap args;
        if(req.body.trimmed().startsWith('{')) {
            args = QJsonDocument::fromJson(req.body).object().toVariantMap();
        }
        for(auto it = req.query.cbegin(); it != req.query.cend(); ++it) {
            args.insert(QString::fromUtf8(it.key()), QString::fromUtf8(it.value()));
        }
        return args;
    };

    if(req.method == "GET" && req.path == "/api/status") {
        sendJson(socket, 200, QJsonDocument(m_controller->statusJson()).toJson(QJsonDocument::Compact));
        return;
    }
    if(req.method == "GET" && req.path == "/api/current") {
        sendJson(socket, 200, QJsonDocument(m_controller->currentTrackJson()).toJson(QJsonDocument::Compact));
        return;
    }
    if(req.method == "POST" && req.path.startsWith("/api/player/")) {
        const QString cmd = QString::fromUtf8(req.path.mid(qstrlen("/api/player/")));
        const QString error = m_controller->execute(cmd, argsFrom());
        if(error.isEmpty()) {
            sendJson(socket, 200, R"({"ok":true})");
        } else {
            sendJson(socket, 400, QByteArray{R"({"ok":false,"error":")"} + error.toUtf8() + R"("})");
        }
        return;
    }
    if(req.method == "POST" && req.path == "/api/command") {
        const QVariantMap args = argsFrom();
        const QString cmd = args.value(u"cmd"_s).toString();
        const QString error = m_controller->execute(cmd, args.value(u"args"_s).toMap());
        if(error.isEmpty()) {
            sendJson(socket, 200, R"({"ok":true})");
        } else {
            sendJson(socket, 400, QByteArray{R"({"ok":false,"error":")"} + error.toUtf8() + R"("})");
        }
        return;
    }
    if(req.method == "GET" && (req.path == "/" || req.path == "/api")) {
        sendJson(socket, 200, QByteArray{R"({"endpoints":["GET /api/status","GET /api/current","POST /api/player/<cmd>","POST /api/player/seek?ms=N","POST /api/player/volume?value=0..1","POST /api/command {\"cmd\":...,\"args\":{...}}","WS /ws"]})"});
        return;
    }
    sendError(socket, 404, "not found");
}

void HttpServer::sendJson(QTcpSocket* socket, int code, const QByteArray& payload)
{
    static const QHash<int, QByteArray> reasons = {
        {200, "OK"}, {400, "Bad Request"}, {404, "Not Found"}, {413, "Payload Too Large"},
    };
    QByteArray response;
    response += "HTTP/1.1 " + QByteArray::number(code) + " " + reasons.value(code, "?") + "\r\n";
    response += "Content-Type: application/json\r\n";
    response += "Access-Control-Allow-Origin: *\r\n";
    response += "Content-Length: " + QByteArray::number(payload.size()) + "\r\n";
    response += "Connection: close\r\n\r\n";
    response += payload;
    socket->write(response);
    socket->disconnectFromHost();
}

void HttpServer::sendError(QTcpSocket* socket, int code, const QByteArray& message)
{
    sendJson(socket, code, QByteArray{R"({"ok":false,"error":")"} + message + R"("})");
}

void HttpServer::upgradeToWebSocket(QTcpSocket* socket, const HttpRequest& req)
{
    if(!req.headers.value("upgrade").toLower().contains("websocket")
       || !req.headers.contains("sec-websocket-key")) {
        sendError(socket, 400, "expected websocket upgrade");
        return;
    }
    const QByteArray accept = QByteArray(
        req.headers.value("sec-websocket-key") + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11");
    const QByteArray hash = QCryptographicHash::hash(accept, QCryptographicHash::Sha1).toBase64();

    QByteArray response;
    response += "HTTP/1.1 101 Switching Protocols\r\n";
    response += "Upgrade: websocket\r\nConnection: Upgrade\r\n";
    response += "Sec-WebSocket-Accept: " + hash + "\r\n\r\n";
    socket->write(response);

    // The socket keeps its connected lifetime but is re-parented to the peer.
    disconnect(socket, nullptr, this, nullptr);
    auto* peer = new WebSocketPeer(socket, this);
    m_wsPeers.append(peer);

    connect(peer, &WebSocketPeer::disconnected, this, [this, peer]() {
        m_wsPeers.removeAll(peer);
    });
    connect(m_controller, &RemoteController::event, peer, [peer](const QString& name, const QJsonObject& payload) {
        const QJsonObject frame{{u"event"_s, name}, {u"data"_s, payload}};
        peer->sendText(QString::fromUtf8(QJsonDocument(frame).toJson(QJsonDocument::Compact)));
    });
    connect(peer, &WebSocketPeer::textReceived, this, [this](const QString& text) {
        // Accept JSON {"cmd":"seek","args":{"ms":1000}} or a bare command word
        QString cmd;
        QVariantMap args;
        const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8());
        if(doc.isObject()) {
            const QJsonObject obj = doc.object();
            cmd = obj.value(u"cmd"_s).toString();
            args = obj.value(u"args"_s).toObject().toVariantMap();
            for(auto it = obj.begin(); it != obj.end(); ++it) {
                if(it.key() != "cmd"_L1 && it.key() != "args"_L1) {
                    args.insert(it.key(), it.value().toVariant());
                }
            }
        } else {
            cmd = text.trimmed();
        }
        m_controller->execute(cmd, args);
    });

    // Greet with a full status snapshot
    const QJsonObject hello{{u"event"_s, u"hello"_s}, {u"data"_s, m_controller->statusJson()}};
    peer->sendText(QString::fromUtf8(QJsonDocument(hello).toJson(QJsonDocument::Compact)));
}
