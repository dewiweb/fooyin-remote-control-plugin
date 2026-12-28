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

#include "remotelogging.h"

#include "remotecontroller.h"

#include <QJsonObject>
#include <QUdpSocket>

#include <osc/OscOutboundPacketStream.h>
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

// Numeric-argument commands: address -> (command, arg name)
QPair<QString, QString> numericCommandForAddress(const QString& address)
{
    static const QHash<QString, QPair<QString, QString>> map = {
        {u"/fooyin/seek"_s,          {u"seek"_s, u"ms"_s}},
        {u"/fooyin/seekforward"_s,   {u"seekforward"_s, u"ms"_s}},
        {u"/fooyin/seekbackward"_s,  {u"seekbackward"_s, u"ms"_s}},
        {u"/fooyin/volume"_s,        {u"volume"_s, u"value"_s}},
    };
    return map.value(address.toLower());
}

// String-argument commands: address -> (command, arg name)
QPair<QString, QString> stringCommandForAddress(const QString& address)
{
    static const QHash<QString, QPair<QString, QString>> map = {
        {u"/fooyin/playmode"_s,     {u"playmode"_s, u"mode"_s}},
        {u"/fooyin/playplaylist"_s, {u"playplaylist"_s, u"name"_s}},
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
        qCWarning(lcRemoteControl) << "[RemoteControl] OSC bind failed on port" << port << ":" << m_socket->errorString();
        return;
    }
    qCDebug(lcRemoteControl) << "[RemoteControl] OSC listening on UDP port" << port;
}

void OscServer::sendReply(const QHostAddress& host, quint16 port)
{
    // Answer /fooyin/status with a bundle carrying the current state + track.
    const QJsonObject status = m_controller->statusJson();
    const QJsonObject track = status.value(u"track"_s).toObject();

    char buffer[2048];
    osc::OutboundPacketStream stream{buffer, sizeof(buffer)};
    stream << osc::BeginBundle()
           << osc::BeginMessage("/fooyin/state")
           << status.value(u"state"_s).toString().toUtf8().constData() << osc::EndMessage
           << osc::BeginMessage("/fooyin/track")
           << track.value(u"title"_s).toString().toUtf8().constData()
           << track.value(u"artist"_s).toString().toUtf8().constData()
           << track.value(u"album"_s).toString().toUtf8().constData()
           << static_cast<osc::int32>(track.value(u"duration_ms"_s).toDouble()) << osc::EndMessage
           << osc::BeginMessage("/fooyin/position")
           << static_cast<osc::int32>(status.value(u"position_ms"_s).toDouble() / 1000.0)
           << osc::EndMessage
           << osc::BeginMessage("/fooyin/volume")
           << static_cast<float>(status.value(u"volume"_s).toDouble()) << osc::EndMessage
           << osc::EndBundle;
    if(stream.IsReady()) {
        m_socket->writeDatagram(stream.Data(), static_cast<qint64>(stream.Size()), host, port);
    }
}

void OscServer::handleMessage(const osc::ReceivedMessage& msg, const QHostAddress& sender,
                              quint16 senderPort)
{
    const QString address = QString::fromUtf8(msg.AddressPattern()).toLower();

    if(address == "/fooyin/status"_L1) {
        sendReply(sender, senderPort);
        return;
    }

    if(const QString cmd = commandForAddress(address); !cmd.isEmpty()) {
        if(const QString error = m_controller->execute(cmd); !error.isEmpty()) {
            qCDebug(lcRemoteControl) << "[RemoteControl] OSC" << address << "->" << error;
        }
        return;
    }

    const auto numeric = numericCommandForAddress(address);
    if(!numeric.first.isEmpty()) {
        QVariantMap args;
        for(auto it = msg.ArgumentsBegin(); it != msg.ArgumentsEnd(); ++it) {
            if(it->IsFloat()) {
                args.insert(numeric.second, static_cast<double>(it->AsFloatUnchecked()));
                break;
            }
            if(it->IsInt32()) {
                args.insert(numeric.second, it->AsInt32Unchecked());
                break;
            }
            if(it->IsDouble()) {
                args.insert(numeric.second, it->AsDoubleUnchecked());
                break;
            }
        }
        if(const QString error = m_controller->execute(numeric.first, args); !error.isEmpty()) {
            qCDebug(lcRemoteControl) << "[RemoteControl] OSC" << address << "->" << error;
        }
        return;
    }

    const auto stringCmd = stringCommandForAddress(address);
    if(!stringCmd.first.isEmpty()) {
        QVariantMap args;
        for(auto it = msg.ArgumentsBegin(); it != msg.ArgumentsEnd(); ++it) {
            if(it->IsString()) {
                args.insert(stringCmd.second, QString::fromUtf8(it->AsStringUnchecked()));
                break;
            }
        }
        if(const QString error = m_controller->execute(stringCmd.first, args); !error.isEmpty()) {
            qCDebug(lcRemoteControl) << "[RemoteControl] OSC" << address << "->" << error;
        }
        return;
    }

    qCDebug(lcRemoteControl) << "[RemoteControl] OSC unhandled address:" << address;
}

void OscServer::handleElement(const osc::ReceivedBundleElement& element, const QHostAddress& sender,
                              quint16 senderPort)
{
    if(element.IsMessage()) {
        handleMessage(osc::ReceivedMessage{element}, sender, senderPort);
    } else if(element.IsBundle()) {
        const osc::ReceivedBundle bundle{element};
        for(auto it = bundle.ElementsBegin(); it != bundle.ElementsEnd(); ++it) {
            handleElement(*it, sender, senderPort);
        }
    }
}

void OscServer::onDatagram()
{
    while(m_socket->hasPendingDatagrams()) {
        QByteArray datagram;
        datagram.resize(static_cast<int>(m_socket->pendingDatagramSize()));
        QHostAddress sender;
        quint16 senderPort = 0;
        m_socket->readDatagram(datagram.data(), datagram.size(), &sender, &senderPort);

        try {
            const osc::ReceivedPacket packet{datagram.constData(),
                                             static_cast<osc::int32>(datagram.size())};
            if(packet.IsMessage()) {
                handleMessage(osc::ReceivedMessage{packet}, sender, senderPort);
            } else if(packet.IsBundle()) {
                const osc::ReceivedBundle bundle{packet};
                for(auto it = bundle.ElementsBegin(); it != bundle.ElementsEnd(); ++it) {
                    handleElement(*it, sender, senderPort);
                }
            }
        } catch(const osc::Exception& e) {
            qCWarning(lcRemoteControl) << "[RemoteControl] OSC parse error:" << e.what();
        }
    }
}
