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

#include "oscserver.h"

#include "remotecontroller.h"

#include <QUdpSocket>

#include <osc/OscReceivedElements.h>

using namespace Qt::StringLiterals;

namespace {
// Map /fooyin/<verb> to a RemoteController command; verbs carrying an
// argument are handled separately.
QString commandForAddress(const QString& address)
{
    static const QHash<QString, QString> map = {
        {u"/fooyin/play"_s, u"play"_s},       {u"/fooyin/pause"_s, u"pause"_s},
        {u"/fooyin/playpause"_s, u"playpause"_s}, {u"/fooyin/toggle"_s, u"playpause"_s},
        {u"/fooyin/stop"_s, u"stop"_s},       {u"/fooyin/next"_s, u"next"_s},
        {u"/fooyin/prev"_s, u"prev"_s},       {u"/fooyin/previous"_s, u"prev"_s},
        {u"/fooyin/random"_s, u"random"_s},   {u"/fooyin/nextalbum"_s, u"nextalbum"_s},
        {u"/fooyin/prevalbum"_s, u"prevalbum"_s},
        {u"/fooyin/mute"_s, u"mute"_s},       {u"/fooyin/volumeup"_s, u"volumeup"_s},
        {u"/fooyin/volumedown"_s, u"volumedown"_s},
    };
    return map.value(address.toLower());
}
} // namespace

OscServer::OscServer(RemoteController* controller, quint16 port, QObject* parent)
    : QObject{parent}
    , m_controller{controller}
{
    m_socket = new QUdpSocket(this);
    connect(m_socket, &QUdpSocket::readyRead, this, &OscServer::onDatagram);
    if(!m_socket->bind(QHostAddress::Any, port)) {
        qWarning() << "[RemoteControl] OSC bind failed on port" << port << ":" << m_socket->errorString();
        return;
    }
    qDebug() << "[RemoteControl] OSC listening on UDP port" << port;
}

void OscServer::onDatagram()
{
    while(m_socket->hasPendingDatagrams()) {
        QByteArray datagram;
        datagram.resize(static_cast<int>(m_socket->pendingDatagramSize()));
        m_socket->readDatagram(datagram.data(), datagram.size());

        try {
            const osc::ReceivedPacket packet{datagram.constData(),
                                             static_cast<osc::int32>(datagram.size())};
            if(!packet.IsMessage()) {
                continue; // bundles ignored — control messages are plain packets
            }
            const osc::ReceivedMessage msg{packet};
            const QString address = QString::fromUtf8(msg.AddressPattern());

            if(const QString cmd = commandForAddress(address); !cmd.isEmpty()) {
                if(const QString error = m_controller->execute(cmd); !error.isEmpty()) {
                    qDebug() << "[RemoteControl] OSC" << address << "->" << error;
                }
                continue;
            }

            if(address == "/fooyin/seek"_L1 || address == "/fooyin/volume"_L1) {
                QVariantMap args;
                for(auto it = msg.ArgumentsBegin(); it != msg.ArgumentsEnd(); ++it) {
                    if(it->IsFloat()) {
                        args.insert(address == "/fooyin/seek"_L1 ? u"ms"_s : u"value"_s,
                                    static_cast<double>(it->AsFloatUnchecked()));
                        break;
                    }
                    if(it->IsInt32()) {
                        args.insert(address == "/fooyin/seek"_L1 ? u"ms"_s : u"value"_s,
                                    it->AsInt32Unchecked());
                        break;
                    }
                    if(it->IsDouble()) {
                        args.insert(address == "/fooyin/seek"_L1 ? u"ms"_s : u"value"_s,
                                    it->AsDoubleUnchecked());
                        break;
                    }
                }
                const QString cmd = address == "/fooyin/seek"_L1 ? u"seek"_s : u"volume"_s;
                if(const QString error = m_controller->execute(cmd, args); !error.isEmpty()) {
                    qDebug() << "[RemoteControl] OSC" << address << "->" << error;
                }
                continue;
            }

            qDebug() << "[RemoteControl] OSC unhandled address:" << address;
        } catch(const osc::Exception& e) {
            qWarning() << "[RemoteControl] OSC parse error:" << e.what();
        }
    }
}
