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

#include "websocketpeer.h"

#include "remotelogging.h"

#include <QTcpSocket>

namespace {
// Network-input caps: a peer may not buffer more than this in a single frame
// or a reassembled message. Exceeding peers are dropped.
constexpr quint64 MaxFramePayload   = 1024 * 1024;
constexpr quint64 MaxMessagePayload = 4 * 1024 * 1024;
} // namespace

WebSocketPeer::WebSocketPeer(QTcpSocket* socket, QObject* parent)
    : QObject{parent}
    , m_socket{socket}
{
    m_socket->setParent(this);
    connect(m_socket, &QTcpSocket::readyRead, this, &WebSocketPeer::onReadyRead);
    connect(m_socket, &QTcpSocket::disconnected, this, [this]() {
        emit disconnected();
        deleteLater();
    });
}

void WebSocketPeer::sendText(const QString& text)
{
    sendFrame(0x1, text.toUtf8());
}

void WebSocketPeer::sendFrame(quint8 opcode, const QByteArray& payload)
{
    if(m_socket->state() != QAbstractSocket::ConnectedState) {
        return;
    }
    QByteArray frame;
    frame.append(static_cast<char>(0x80 | opcode)); // FIN + opcode
    const auto len = static_cast<quint64>(payload.size());
    if(len < 126) {
        frame.append(static_cast<char>(len));
    } else if(len <= 0xFFFF) {
        frame.append(static_cast<char>(126));
        frame.append(static_cast<char>((len >> 8) & 0xFF));
        frame.append(static_cast<char>(len & 0xFF));
    } else {
        frame.append(static_cast<char>(127));
        for(int i = 7; i >= 0; --i) {
            frame.append(static_cast<char>((len >> (i * 8)) & 0xFF));
        }
    }
    frame.append(payload);
    m_socket->write(frame);
}

void WebSocketPeer::onReadyRead()
{
    m_buffer += m_socket->readAll();

    while(true) {
        if(m_buffer.size() < 2) {
            return;
        }
        const quint8 b0 = static_cast<quint8>(m_buffer.at(0));
        const quint8 b1 = static_cast<quint8>(m_buffer.at(1));
        const bool fin = b0 & 0x80;
        const quint8 opcode = b0 & 0x0F;
        const bool masked = b1 & 0x80;
        quint64 len = b1 & 0x7F;

        qsizetype headerSize = 2;
        if(len == 126) {
            if(m_buffer.size() < 4) return;
            len = (static_cast<quint8>(m_buffer.at(2)) << 8) | static_cast<quint8>(m_buffer.at(3));
            headerSize = 4;
        } else if(len == 127) {
            if(m_buffer.size() < 10) return;
            len = 0;
            for(int i = 0; i < 8; ++i) {
                len = (len << 8) | static_cast<quint8>(m_buffer.at(2 + i));
            }
            headerSize = 10;
        }
        if(len > MaxFramePayload) {
            qCWarning(lcRemoteControl) << "[RemoteControl] WS frame too large (" << len << ")- closing";
            sendFrame(0x8, {});
            m_socket->disconnectFromHost();
            return;
        }
        if(masked) {
            headerSize += 4;
        }
        if(m_buffer.size() < headerSize + static_cast<qsizetype>(len)) {
            return; // incomplete frame — wait for more data
        }

        QByteArray payload = m_buffer.mid(headerSize, static_cast<qsizetype>(len));
        if(masked) {
            const char* mask = m_buffer.constData() + headerSize - 4;
            for(qsizetype i = 0; i < payload.size(); ++i) {
                payload[i] = payload.at(i) ^ mask[i % 4];
            }
        }
        m_buffer.remove(0, headerSize + static_cast<qsizetype>(len));

        switch(opcode) {
            case 0x8: // close
                sendFrame(0x8, {});
                m_socket->disconnectFromHost();
                return;
            case 0x9: // ping → pong
                sendFrame(0xA, payload);
                break;
            case 0xA: // pong — ignore
                break;
            case 0x0: // continuation
            case 0x1: // text
            case 0x2: { // binary
                if(opcode != 0x0) {
                    m_fragmentOpcode = opcode;
                }
                if(static_cast<quint64>(m_fragmented.size() + payload.size()) > MaxMessagePayload) {
                    qCWarning(lcRemoteControl) << "[RemoteControl] WS message too large - closing";
                    sendFrame(0x8, {});
                    m_socket->disconnectFromHost();
                    return;
                }
                m_fragmented += payload;
                if(fin) {
                    if(m_fragmentOpcode == 0x1) {
                        emit textReceived(QString::fromUtf8(m_fragmented));
                    }
                    m_fragmented.clear();
                    m_fragmentOpcode = 0;
                }
                break;
            }
            default:
                break; // unknown opcode — skip
        }
    }
}
