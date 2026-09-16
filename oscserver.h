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

#include <osc/OscReceivedElements.h>

class QUdpSocket;
class QHostAddress;
class RemoteController;

/*!
 * Inbound OSC listener on a UDP socket (oscpack for packet parsing).
 * Accepts plain messages and bundles (recursively).
 *
 * Accepted addresses:
 *   /fooyin/play /pause /playpause /stop /next /prev /random
 *   /fooyin/nextalbum /prevalbum /mute /volumeup /volumedown
 *   /fooyin/seek          <ms>          absolute position
 *   /fooyin/seekforward   <ms>          relative seek
 *   /fooyin/seekbackward  <ms>          relative seek
 *   /fooyin/volume        <0.0-1.0>
 *   /fooyin/playmode      <name>        default|repeatplaylist|repeattrack|...
 *   /fooyin/playplaylist  <name>
 *   /fooyin/status — replies with a bundle (state+track+position+volume)
 *                    sent back to the sender's address/port
 */
class OscServer : public QObject
{
    Q_OBJECT

public:
    OscServer(RemoteController* controller, quint16 port, QObject* parent = nullptr);

private:
    void onDatagram();
    void handleMessage(const osc::ReceivedMessage& msg, const QHostAddress& sender,
                       quint16 senderPort);
    void handleElement(const osc::ReceivedBundleElement& element, const QHostAddress& sender,
                       quint16 senderPort);
    void sendReply(const QHostAddress& host, quint16 port);

    RemoteController* m_controller;
    QUdpSocket* m_socket;
};
