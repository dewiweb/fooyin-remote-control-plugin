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

#include "oscemitter.h"

#include "remotelogging.h"

#include "remotecontroller.h"

#include <QJsonObject>
#include <QUdpSocket>

#include <osc/OscOutboundPacketStream.h>

using namespace Qt::StringLiterals;

OscEmitter::OscEmitter(RemoteController* controller, const QHostAddress& host, quint16 port,
                       QObject* parent)
    : QObject{parent}
    , m_host{host}
    , m_port{port}
{
    m_socket = new QUdpSocket(this);
    connect(controller, &RemoteController::event, this, &OscEmitter::onEvent);
    qCDebug(lcRemoteControl) << "[RemoteControl] OSC emitter ->" << host.toString() << ":" << port;
}

void OscEmitter::send(const QByteArray& data)
{
    m_socket->writeDatagram(data, m_host, m_port);
}

void OscEmitter::onEvent(const QString& name, const QJsonObject& payload)
{
    char buffer[2048];
    osc::OutboundPacketStream stream{buffer, sizeof(buffer)};

    if(name == "state"_L1) {
        stream << osc::BeginMessage("/fooyin/state")
               << payload.value(u"state"_s).toString().toUtf8().constData()
               << osc::EndMessage;
    } else if(name == "track"_L1) {
        stream << osc::BeginMessage("/fooyin/track")
               << payload.value(u"title"_s).toString().toUtf8().constData()
               << payload.value(u"artist"_s).toString().toUtf8().constData()
               << payload.value(u"album"_s).toString().toUtf8().constData()
               << static_cast<osc::int32>(payload.value(u"duration_ms"_s).toDouble())
               << osc::EndMessage;
    } else if(name == "position"_L1) {
        stream << osc::BeginMessage("/fooyin/position")
               << static_cast<osc::int32>(payload.value(u"seconds"_s).toDouble())
               << osc::EndMessage;
    } else if(name == "volume"_L1) {
        stream << osc::BeginMessage("/fooyin/volume")
               << static_cast<float>(payload.value(u"volume"_s).toDouble())
               << osc::EndMessage;
    } else {
        return;
    }

    if(stream.IsReady()) {
        send(QByteArray{stream.Data(), static_cast<int>(stream.Size())});
    }
}
