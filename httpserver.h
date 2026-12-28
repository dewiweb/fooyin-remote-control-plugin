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

#pragma once

#include <QHash>
#include <QHostAddress>
#include <QObject>

class QTcpServer;
class QTcpSocket;
class QTimer;
class RemoteController;
class WebSocketPeer;

/*!
 * Minimal HTTP/1.1 server on QTcpServer (QtHttpServer isn't part of the
 * system Qt 6.4). Routes the REST API and upgrades /ws connections to
 * WebSocket peers that receive player events and accept JSON commands.
 *
 * REST:
 *   GET  /api/status
 *   GET  /api/current
 *   POST /api/player/<cmd>            play|pause|playpause|stop|next|prev|
 *                                     random|nextalbum|prevalbum|mute|
 *                                     volumeup|volumedown
 *   POST /api/player/seek?ms=<n>
 *   POST /api/player/volume?value=<f>
 *   (POST bodies may also be a JSON object: {"cmd":"seek","ms":1234})
 * WS:
 *   GET /ws  — pushes {"event":...,"data":{...}} frames; accepts
 *              {"cmd":"...","args":{...}} or plain "play" text frames.
 */
class HttpServer : public QObject
{
    Q_OBJECT

public:
    HttpServer(RemoteController* controller, const QHostAddress& bindAddress, quint16 port,
               QObject* parent = nullptr);

private:
    struct HttpRequest
    {
        QByteArray method;
        QByteArray path;    // decoded, without query
        QHash<QByteArray, QByteArray> query;
        QHash<QByteArray, QByteArray> headers;
        QByteArray body;
    };

    void onNewConnection();
    void onSocketReadyRead(QTcpSocket* socket);
    void handleRequest(QTcpSocket* socket, const HttpRequest& req);
    void upgradeToWebSocket(QTcpSocket* socket, const HttpRequest& req);
    static void sendJson(QTcpSocket* socket, int code, const QByteArray& payload,
                         const QByteArray& extraHeaders = {});
    static void sendBinary(QTcpSocket* socket, int code, const QByteArray& contentType,
                           const QByteArray& payload);
    static void sendError(QTcpSocket* socket, int code, const QByteArray& message);
    static HttpRequest parseRequest(const QByteArray& raw, bool* ok);

    RemoteController* m_controller;
    QTcpServer* m_server;
    QHash<QTcpSocket*, QByteArray> m_pending; // partial request buffers
    QHash<QTcpSocket*, QTimer*> m_idleTimers; // per-connection idle timeout
    QList<WebSocketPeer*> m_wsPeers;
};
