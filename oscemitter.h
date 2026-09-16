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

#include <QHostAddress>
#include <QObject>

class QUdpSocket;
class RemoteController;

/*!
 * Outbound OSC emitter: forwards player events to a configured host:port.
 *
 *   /fooyin/state    <string>          playing|paused|stopped
 *   /fooyin/track    <s:title> <s:artist> <s:album> <i:duration_ms>
 *   /fooyin/position <int seconds>
 *   /fooyin/volume   <float>
 */
class OscEmitter : public QObject
{
    Q_OBJECT

public:
    OscEmitter(RemoteController* controller, const QHostAddress& host, quint16 port,
               QObject* parent = nullptr);

private:
    void onEvent(const QString& name, const QJsonObject& payload);
    void send(const QByteArray& data);

    QUdpSocket* m_socket;
    QHostAddress m_host;
    quint16 m_port;
};
