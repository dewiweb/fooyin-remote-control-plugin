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

#include <QObject>

class QTcpSocket;

/*!
 * Minimal RFC 6455 server-side WebSocket peer (text frames, ping/pong,
 * close). Client frames are masked per spec; server frames are sent
 * unmasked. No fragmentation support for incoming messages beyond
 * continuation-frame accumulation.
 */
class WebSocketPeer : public QObject
{
    Q_OBJECT

public:
    explicit WebSocketPeer(QTcpSocket* socket, QObject* parent = nullptr);

    void sendText(const QString& text);

Q_SIGNALS:
    void textReceived(const QString& text);
    void disconnected();

private:
    void onReadyRead();
    void sendFrame(quint8 opcode, const QByteArray& payload);

    QTcpSocket* m_socket;
    QByteArray m_buffer;
    QByteArray m_fragmented; // accumulated payload across fragmented messages
    quint8 m_fragmentOpcode{0};
};
