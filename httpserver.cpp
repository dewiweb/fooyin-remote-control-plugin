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

#include "remotelogging.h"

#include "remotecontroller.h"
#include "websocketpeer.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace {
constexpr int MaxRequestSize = 64 * 1024;
constexpr int IdleTimeoutMs  = 30000;

QHash<QByteArray, QByteArray> parseQuery(const QByteArray& queryString)
{
    QHash<QByteArray, QByteArray> out;
    for(const QByteArray& pair : queryString.split('&')) {
        if(pair.isEmpty()) continue;
        const qsizetype eq = pair.indexOf('=');
        const QByteArray k = eq < 0 ? pair : pair.left(eq);
        const QByteArray v = eq < 0 ? QByteArray{} : pair.mid(eq + 1);
        QByteArray key = k;
        QByteArray value = v;
        key.replace('+', ' ');
        value.replace('+', ' ');
        out[QByteArray::fromPercentEncoding(key)] = QByteArray::fromPercentEncoding(value);
    }
    return out;
}
} // namespace

HttpServer::HttpServer(RemoteController* controller, const QHostAddress& bindAddress, quint16 port,
                       QObject* parent)
    : QObject{parent}
    , m_controller{controller}
{
    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection, this, &HttpServer::onNewConnection);
    if(!m_server->listen(bindAddress, port)) {
        qCWarning(lcRemoteControl) << "[RemoteControl] HTTP listen failed on" << bindAddress.toString() << ":" << port
                   << "-" << m_server->errorString();
        return;
    }
    qCDebug(lcRemoteControl) << "[RemoteControl] HTTP+WS listening on" << bindAddress.toString() << ":" << port;
}

void HttpServer::onNewConnection()
{
    while(QTcpSocket* socket = m_server->nextPendingConnection()) {
        m_pending[socket] = {};
        auto* idleTimer = new QTimer(socket);
        idleTimer->setSingleShot(true);
        idleTimer->setInterval(IdleTimeoutMs);
        connect(idleTimer, &QTimer::timeout, socket, [socket]() { socket->disconnectFromHost(); });
        idleTimer->start();
        m_idleTimers[socket] = idleTimer;
        connect(socket, &QTcpSocket::readyRead, this, [this, socket]() { onSocketReadyRead(socket); });
        connect(socket, &QTcpSocket::disconnected, this, [this, socket]() {
            m_pending.remove(socket);
            m_idleTimers.remove(socket);
            socket->deleteLater();
        });
    }
}

void HttpServer::onSocketReadyRead(QTcpSocket* socket)
{
    if(QTimer* timer = m_idleTimers.value(socket)) {
        timer->start(); // restart the idle countdown
    }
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
        if(l.toLower().startsWith("content-length:")) {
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
    auto sendOk = [socket](const QString& error) {
        if(error.isEmpty()) {
            sendJson(socket, 200, R"({"ok":true})");
        } else {
            sendJson(socket, 400,
                     QJsonDocument(QJsonObject{{u"ok"_s, false}, {u"error"_s, error}})
                         .toJson(QJsonDocument::Compact));
        }
    };

    if(req.method == "OPTIONS") { // CORS preflight
        sendJson(socket, 200, QByteArray{},
                 "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
                 "Access-Control-Allow-Headers: Content-Type\r\n"
                 "Access-Control-Max-Age: 86400\r\n");
        return;
    }
    if(req.method == "GET" && req.path == "/api/status") {
        sendJson(socket, 200, QJsonDocument(m_controller->statusJson()).toJson(QJsonDocument::Compact));
        return;
    }
    if(req.method == "GET" && req.path == "/api/current") {
        sendJson(socket, 200, QJsonDocument(m_controller->currentTrackJson()).toJson(QJsonDocument::Compact));
        return;
    }
    if(req.method == "GET" && req.path == "/api/playlists") {
        sendJson(socket, 200, QJsonDocument(m_controller->playlistsJson()).toJson(QJsonDocument::Compact));
        return;
    }
    if(req.method == "GET" && req.path == "/api/library/search") {
        const QString q = QString::fromUtf8(req.query.value("q"));
        const int limit = QString::fromUtf8(req.query.value("limit", "50")).toInt();
        sendJson(socket, 200,
                 QJsonDocument(m_controller->librarySearchJson(q, std::clamp(limit, 1, 500)))
                     .toJson(QJsonDocument::Compact));
        return;
    }
    if((req.method == "POST" || req.method == "GET") && req.path.startsWith("/api/player/")) {
        const QString cmd = QString::fromUtf8(req.path.mid(qstrlen("/api/player/")));
        sendOk(m_controller->execute(cmd, argsFrom()));
        return;
    }
    if(req.method == "POST" && req.path == "/api/command") {
        const QVariantMap args = argsFrom();
        const QString cmd = args.value(u"cmd"_s).toString();
        QVariantMap cmdArgs = args.value(u"args"_s).toMap();
        // Also accept flat params: {"cmd":"seek","ms":1000}
        for(auto it = args.cbegin(); it != args.cend(); ++it) {
            if(it.key() != "cmd"_L1 && it.key() != "args"_L1) {
                cmdArgs.insert(it.key(), it.value());
            }
        }
        sendOk(m_controller->execute(cmd, cmdArgs));
        return;
    }
    if(req.method == "GET" && req.path == "/api") {
        sendJson(socket, 200,
                 QJsonDocument(QJsonObject{{u"endpoints"_s, QJsonArray::fromStringList({
                     u"GET /api/status"_s, u"GET /api/current"_s, u"GET /api/playlists"_s,
                     u"GET /api/library/search?q=&limit="_s,
                     u"POST /api/player/<cmd>"_s, u"POST /api/command"_s, u"WS /ws"_s})}})
                     .toJson(QJsonDocument::Compact));
        return;
    }
    if(req.method == "GET" && req.path == "/") {
        static const QByteArray page{R"HTML(<!DOCTYPE html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>fooyin remote</title><style>
body{background:#18181c;color:#eee;font-family:sans-serif;max-width:480px;margin:2em auto;padding:0 1em}
h2{font-size:1em;color:#888;font-weight:normal}
#track{font-size:1.3em;font-weight:bold}#sub{color:#aaa;margin-bottom:1em}
#bar{height:8px;background:#333;border-radius:4px;cursor:pointer;margin:1em 0}
#fill{height:100%;width:0;background:#4a9;border-radius:4px}
button{background:#2a2a33;color:#eee;border:0;border-radius:6px;padding:.8em 1.2em;font-size:1em;margin:.2em;cursor:pointer}
button:hover{background:#3a3a45}
input[type=range]{width:100%}
#state{color:#4a9}
</style></head><body>
<h2>fooyin remote</h2>
<div id="track">—</div><div id="sub"></div>
<div id="bar"><div id="fill"></div></div>
<div><span id="pos">0:00</span> / <span id="dur">0:00</span> — <span id="state">?</span></div>
<div><button onclick="cmd('prev')">⏮</button><button onclick="cmd('playpause')">⏯</button>
<button onclick="cmd('stop')">⏹</button><button onclick="cmd('next')">⏭</button>
<button onclick="cmd('random')">🔀</button></div>
<div><input type="range" id="vol" min="0" max="100" oninput="vol(this.value)"></div>
<script>
const ws=new WebSocket('ws://'+location.host+'/ws');let dur=0,posS=0;
const fmt=s=>Math.floor(s/60)+':'+String(Math.floor(s%60)).padStart(2,'0');
function cmd(c){fetch('/api/player/'+c,{method:'POST'})}
function vol(v){fetch('/api/player/volume?value='+(v/100),{method:'POST'})}
function render(d){if(d.track&&d.track.title){document.getElementById('track').textContent=d.track.title;
document.getElementById('sub').textContent=[d.track.artist,d.track.album].filter(Boolean).join(' — ');
dur=(d.track.duration_ms||0)/1000;document.getElementById('dur').textContent=fmt(dur);}
document.getElementById('state').textContent=d.state;
if(d.volume!==undefined)document.getElementById('vol').value=Math.round(d.volume*100);}
ws.onmessage=e=>{const m=JSON.parse(e.data);if(m.event==='hello'){render(m.data);posS=(m.data.position_ms||0)/1000}
else if(m.event==='state'){document.getElementById('state').textContent=m.data.state}
else if(m.event==='track'){render({track:m.data,state:document.getElementById('state').textContent})}
else if(m.event==='position'){posS=m.data.seconds} else if(m.event==='volume'){document.getElementById('vol').value=Math.round(m.data.volume*100)}};
setInterval(()=>{if(document.getElementById('state').textContent==='playing')posS++;
document.getElementById('pos').textContent=fmt(posS);
document.getElementById('fill').style.width=dur?Math.min(100,posS/dur*100)+'%':'0'},1000);
document.getElementById('bar').onclick=e=>{if(!dur)return;
const r=e.currentTarget.getBoundingClientRect();fetch('/api/player/seek?ms='+Math.round((e.clientX-r.left)/r.width*dur*1000),{method:'POST'})};
</script></body></html>)HTML"};
        QByteArray response;
        response += "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n";
        response += "Content-Length: " + QByteArray::number(page.size()) + "\r\n";
        response += "Connection: close\r\n\r\n";
        response += page;
        socket->write(response);
        socket->disconnectFromHost();
        return;
    }
    sendError(socket, 404, "not found");
}

void HttpServer::sendJson(QTcpSocket* socket, int code, const QByteArray& payload, const QByteArray& extraHeaders)
{
    static const QHash<int, QByteArray> reasons = {
        {200, "OK"}, {400, "Bad Request"}, {404, "Not Found"}, {413, "Payload Too Large"},
    };
    QByteArray response;
    response += "HTTP/1.1 " + QByteArray::number(code) + " " + reasons.value(code, "?") + "\r\n";
    response += "Content-Type: application/json\r\n";
    response += "Access-Control-Allow-Origin: *\r\n";
    response += extraHeaders;
    response += "Content-Length: " + QByteArray::number(payload.size()) + "\r\n";
    response += "Connection: close\r\n\r\n";
    response += payload;
    socket->write(response);
    socket->disconnectFromHost();
}

void HttpServer::sendError(QTcpSocket* socket, int code, const QByteArray& message)
{
    const QJsonObject body{{u"ok"_s, false}, {u"error"_s, QString::fromUtf8(message)}};
    sendJson(socket, code, QJsonDocument(body).toJson(QJsonDocument::Compact));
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
    if(QTimer* timer = m_idleTimers.take(socket)) {
        timer->stop();
        timer->deleteLater();
    }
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
