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
    if(req.method == "GET" && req.path == "/api/playlist/tracks") {
        const QString pl = QString::fromUtf8(req.query.value("playlist"));
        const int offset = QString::fromUtf8(req.query.value("offset", "0")).toInt();
        const int limit = QString::fromUtf8(req.query.value("limit", "200")).toInt();
        sendJson(socket, 200,
                 QJsonDocument(m_controller->playlistTracksJson(pl, std::max(0, offset), std::clamp(limit, 1, 1000)))
                     .toJson(QJsonDocument::Compact));
        return;
    }
    if(req.method == "GET" && req.path == "/api/library/artists") {
        sendJson(socket, 200, QJsonDocument(m_controller->libraryArtistsJson()).toJson(QJsonDocument::Compact));
        return;
    }
    if(req.method == "GET" && req.path == "/api/library/albums") {
        const QString artist = QString::fromUtf8(req.query.value("artist"));
        sendJson(socket, 200, QJsonDocument(m_controller->libraryAlbumsJson(artist)).toJson(QJsonDocument::Compact));
        return;
    }
    if(req.method == "GET" && req.path == "/api/library/tracks") {
        const QString artist = QString::fromUtf8(req.query.value("artist"));
        const QString album = QString::fromUtf8(req.query.value("album"));
        sendJson(socket, 200,
                 QJsonDocument(m_controller->libraryTracksJson(artist, album)).toJson(QJsonDocument::Compact));
        return;
    }
    if(req.method == "GET" && (req.path == "/api/artwork" || req.path == "/api/artwork/current")) {
        QByteArray mime;
        QByteArray data;
        if(req.path == "/api/artwork/current") {
            data = m_controller->artworkForCurrent(&mime);
        } else {
            data = m_controller->artworkForPath(QString::fromUtf8(req.query.value("path")), &mime);
        }
        if(data.isEmpty()) {
            sendError(socket, 404, "no artwork");
            return;
        }
        sendBinary(socket, 200, mime, data);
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
                     u"GET /api/playlist/tracks?playlist=&offset=&limit="_s,
                     u"GET /api/library/search?q=&limit="_s, u"GET /api/library/artists"_s,
                     u"GET /api/library/albums?artist="_s, u"GET /api/library/tracks?artist=&album="_s,
                     u"GET /api/artwork?path="_s, u"GET /api/artwork/current"_s,
                     u"POST /api/player/<cmd>"_s, u"POST /api/command"_s, u"WS /ws"_s})}})
                     .toJson(QJsonDocument::Compact));
        return;
    }
    if(req.method == "GET" && req.path == "/") {
        static const QByteArray page{R"HTML(
<!DOCTYPE html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>fooyin remote</title><style>
:root{--bg:#18181c;--panel:#202027;--panel2:#2a2a33;--fg:#eee;--dim:#888;--accent:#4a9}
*{box-sizing:border-box}
body{background:var(--bg);color:var(--fg);font-family:sans-serif;margin:0;padding:0;height:100vh;display:flex;flex-direction:column}
#top{display:flex;gap:1em;padding:.8em 1em;background:var(--panel);align-items:center;flex-wrap:wrap}
#art{width:96px;height:96px;border-radius:6px;background:var(--panel2);object-fit:cover;flex:none}
#artdiv{width:96px;height:96px;flex:none;position:relative}
#mid{flex:1;min-width:220px}
#track{font-size:1.15em;font-weight:bold;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
#sub{color:#aaa;font-size:.9em;margin-bottom:.4em;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
#bar{height:8px;background:#333;border-radius:4px;cursor:pointer;margin:.5em 0}
#fill{height:100%;width:0;background:var(--accent);border-radius:4px}
#times{font-size:.85em;color:#aaa}#state{color:var(--accent)}
#ctrl{display:flex;align-items:center;gap:.2em}
button{background:var(--panel2);color:var(--fg);border:0;border-radius:6px;padding:.55em .8em;font-size:1em;cursor:pointer}
button:hover{background:#3a3a45}
button.on{background:var(--accent);color:#111}
#vol{width:110px}
#tabs{display:flex;gap:.3em;padding:.4em 1em 0;background:var(--panel)}
#tabs button{border-radius:6px 6px 0 0;padding:.5em 1.2em}
#tabs button.on{background:var(--bg);color:var(--fg);box-shadow:inset 0 -2px 0 var(--accent)}
.tbtn{width:2.5em;height:2.5em;padding:0;display:inline-flex;align-items:center;justify-content:center;flex:none}
.tbtn svg{width:1.25em;height:1.25em;display:block}
#main{flex:1;overflow:hidden;display:flex;flex-direction:column;padding:0 1em 1em}
.page{flex:1;overflow-y:auto;display:none}
.page.on{display:block}
.cols{display:flex;flex:1;min-height:0;gap:.6em;padding-top:.6em}
#page-lib.on{display:flex;flex-direction:column}
#page-lib .tbin{flex:none}
#col-artists,#col-albums,#col-tracks{min-height:0}
.col{flex:1;overflow-y:auto;background:var(--panel);border-radius:6px;padding:.3em}
.row{padding:.35em .5em;border-radius:4px;cursor:pointer;font-size:.92em;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.row:hover{background:var(--panel2)}
.row.sel{background:#345;color:#fff}
.row.playing,.prow.playing{color:var(--accent);font-weight:bold}
.row .dim{color:var(--dim);font-size:.85em}
.row .idx{display:inline-block;width:2.2em;color:var(--dim);font-size:.8em}
.plistrow{display:flex;align-items:center;gap:.4em}
.plistrow .t{flex:1;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.prow{padding:.3em .5em;border-radius:4px;display:flex;gap:.5em;align-items:center;cursor:pointer}
.prow:hover{background:var(--panel2)}
select,input[type=text]{background:var(--panel2);color:var(--fg);border:0;border-radius:6px;padding:.5em;font-size:1em}
#plsel{margin:.6em 0}
.tbin{padding:.6em 0;display:flex;gap:.5em}
.mini{padding:.15em .5em;font-size:.8em}
a.act{color:var(--accent);cursor:pointer;font-size:.85em;margin-left:.5em;text-decoration:none}
#sentinel{height:30px}
.empty{color:var(--dim);padding:1em;text-align:center}
</style></head><body>
<div id="top">
  <div id="artdiv"><img id="art" alt=""></div>
  <div id="mid">
    <div id="track">—</div><div id="sub"></div>
    <div id="bar"><div id="fill"></div></div>
    <div id="times"><span id="pos">0:00</span> / <span id="dur">0:00</span> — <span id="state">?</span></div>
  </div>
  <div id="ctrl">
    <button class="tbtn" onclick="cmd('prev')" title="Précédent"><svg viewBox="0 0 24 24" fill="currentColor"><path d="M6 5h2.5v14H6z"/><path d="M20 5v14L9.5 12z"/></svg></button>
    <button class="tbtn" id="btn-pp" onclick="cmd('playpause')" title="Lecture/Pause"><svg viewBox="0 0 24 24" fill="currentColor"><path d="M8 5v14l11-7z"/></svg></button>
    <button class="tbtn" onclick="cmd('stop')" title="Stop"><svg viewBox="0 0 24 24" fill="currentColor"><rect x="6" y="6" width="12" height="12" rx="1.5"/></svg></button>
    <button class="tbtn" onclick="cmd('next')" title="Suivant"><svg viewBox="0 0 24 24" fill="currentColor"><path d="M4 5v14l11-7z"/><path d="M15.5 5h2.5v14h-2.5z"/></svg></button>
    <button class="tbtn" id="btn-rnd" onclick="cmd('random')" title="Aléatoire"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><polyline points="16 3 21 3 21 8"/><line x1="4" y1="20" x2="21" y2="3"/><polyline points="21 16 21 21 16 21"/><line x1="15" y1="15" x2="21" y2="21"/><line x1="4" y1="4" x2="9" y2="9"/></svg></button>
    <input type="range" id="vol" min="0" max="100">
  </div>
</div>
<div id="tabs">
  <button id="tab-pl" class="on" onclick="showTab('pl')">Playlist</button>
  <button id="tab-lib" onclick="showTab('lib')">Bibliothèque</button>
  <button id="tab-srch" onclick="showTab('srch')">Recherche</button>
</div>
<div id="main">
  <div class="page on" id="page-pl">
    <div class="tbin"><select id="plsel" onchange="plReload()"></select></div>
    <div id="pllist"></div><div id="sentinel"></div>
  </div>
  <div class="page" id="page-lib">
    <div class="tbin"><input type="text" id="artfilter" placeholder="Filtrer les artistes…" oninput="renderArtists()"></div>
    <div class="cols">
      <div class="col" id="col-artists"></div>
      <div class="col" id="col-albums"></div>
      <div class="col" id="col-tracks"></div>
    </div>
  </div>
  <div class="page" id="page-srch">
    <div class="tbin"><input type="text" id="srchinput" placeholder="Rechercher dans la bibliothèque…" style="flex:1"></div>
    <div id="srchres"></div>
  </div>
</div>
<script>
const ws=new WebSocket('ws://'+location.host+'/ws');
let dur=0,posS=0,curPath='',vol=0;
let playlists=[],plSel='',plOffset=0,plTotal=0,plLoading=false;
let libArtists=[],libAlbums=[],libTracks=[],selArtist='',selAlbum='';
const fmt=s=>Math.floor(s/60)+':'+String(Math.floor(s%60)).padStart(2,'0');
const esc=s=>String(s??'').replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));
function cmd(c){fetch('/api/player/'+c,{method:'POST'})}
function api(cmdName,args){fetch('/api/command',{method:'POST',headers:{'Content-Type':'application/json'},
body:JSON.stringify(Object.assign({cmd:cmdName},args||{}))})}
document.getElementById('vol').oninput=e=>{fetch('/api/player/volume?value='+(e.target.value/100),{method:'POST'})};

const ICO_PLAY='<svg viewBox="0 0 24 24" fill="currentColor"><path d="M8 5v14l11-7z"/></svg>';
const ICO_PAUSE='<svg viewBox="0 0 24 24" fill="currentColor"><path d="M6.5 5h4v14h-4zM13.5 5h4v14h-4z"/></svg>';
function setState(st){document.getElementById('state').textContent=st;
 document.getElementById('btn-pp').innerHTML=(st==='playing')?ICO_PAUSE:ICO_PLAY}
function render(d){
 if(d.track&&d.track.title){document.getElementById('track').textContent=d.track.title;
 document.getElementById('sub').textContent=[d.track.artist,d.track.album].filter(Boolean).join(' — ');
 dur=(d.track.duration_ms||0)/1000;document.getElementById('dur').textContent=fmt(dur);
 curPath=d.track.path||'';
 document.getElementById('art').src=curPath?('/api/artwork?path='+encodeURIComponent(curPath)):'';
 }
 if(d.state)setState(d.state);
 if(d.volume!==undefined){vol=d.volume;document.getElementById('vol').value=Math.round(d.volume*100)}
}
ws.onmessage=e=>{const m=JSON.parse(e.data);
 if(m.event==='hello'){render(m.data);posS=(m.data.position_ms||0)/1000}
 else if(m.event==='state'){setState(m.data.state)}
 else if(m.event==='track'){render({track:m.data});markPlaying()}
 else if(m.event==='position'){posS=m.data.seconds}
 else if(m.event==='volume'){vol=m.data.volume;document.getElementById('vol').value=Math.round(m.data.volume*100)}
 else if(m.event==='library'){loadArtists()}
};
setInterval(()=>{if(document.getElementById('state').textContent==='playing')posS++;
document.getElementById('pos').textContent=fmt(posS);
document.getElementById('fill').style.width=dur?Math.min(100,posS/dur*100)+'%':'0'},1000);
document.getElementById('bar').onclick=e=>{if(!dur)return;
const r=e.currentTarget.getBoundingClientRect();
const ms=Math.round((e.clientX-r.left)/r.width*dur*1000);
fetch('/api/player/seek?ms='+ms,{method:'POST'});posS=ms/1000};

/* ---------- onglets ---------- */
function showTab(t){
 for(const x of['pl','lib','srch']){document.getElementById('tab-'+x).classList.toggle('on',x===t);
 document.getElementById('page-'+x).classList.toggle('on',x===t)}
 if(t==='pl'&&!plSel)loadPlaylists();
 if(t==='lib'&&!libArtists.length)loadArtists();
}

/* ---------- playlist ---------- */
async function loadPlaylists(){
 const d=await(await fetch('/api/playlists')).json();playlists=d.playlists;
 const sel=document.getElementById('plsel');sel.innerHTML='';
 for(const p of playlists){const o=document.createElement('option');o.value=p.name;
 o.textContent=p.name+(p.active?' ●':'')+' ('+p.tracks+')';if(p.active)o.selected=true;sel.appendChild(o)}
 const act=playlists.find(p=>p.active);plSel=act?act.name:(playlists[0]?.name||'');
 plReload();
}
async function plReload(){
 plOffset=0;document.getElementById('pllist').innerHTML='';
 plSel=document.getElementById('plsel').value||plSel;
 await plMore();
}
async function plMore(){
 if(plLoading||!plSel)return;if(plTotal&&plOffset>=plTotal)return;
 plLoading=true;
 const d=await(await fetch('/api/playlist/tracks?playlist='+encodeURIComponent(plSel)+'&offset='+plOffset+'&limit=200')).json();
 plTotal=d.total||0;plOffset+=d.tracks.length;
 const list=document.getElementById('pllist');
 for(const t of d.tracks){
  const div=document.createElement('div');
  div.className='prow'+(t.playing?' playing':'');div.dataset.index=t.index;div.dataset.path=t.path||'';
  div.innerHTML='<span class="idx">'+(t.index+1)+'</span><span class="t">'+esc(t.title)+'</span>'+
  '<span class="dim">'+esc(t.artist||'')+'</span><span class="dim">'+fmt((t.duration_ms||0)/1000)+'</span>';
  div.onclick=()=>api('playindex',{playlist:plSel,index:t.index});
  list.appendChild(div);
 }
 plLoading=false;
}
new IntersectionObserver(es=>{if(es[0].isIntersecting)plMore()},{root:document.getElementById('page-pl')}).observe(document.getElementById('sentinel'));
function markPlaying(){
 document.querySelectorAll('#pllist .prow').forEach(r=>{
  r.classList.toggle('playing',!!curPath&&r.dataset.path===curPath);
 });
}

/* ---------- bibliothèque ---------- */
async function loadArtists(){
 const d=await(await fetch('/api/library/artists')).json();
 libArtists=d.artists.sort((a,b)=>a.name.localeCompare(b.name));renderArtists();
}
function renderArtists(){
 const f=(document.getElementById('artfilter').value||'').toLowerCase();
 const col=document.getElementById('col-artists');col.innerHTML='';
 for(const a of libArtists){
  if(f&&!a.name.toLowerCase().includes(f))continue;
  const div=document.createElement('div');div.className='row'+(a.name===selArtist?' sel':'');
  div.innerHTML=esc(a.name)+' <span class="dim">('+a.albums+')</span>';
  div.onclick=()=>{selArtist=a.name;selAlbum='';renderArtists();loadAlbums(a.name);
  document.getElementById('col-tracks').innerHTML=''};
  col.appendChild(div);
 }
 if(!col.children.length)col.innerHTML='<div class="empty">aucun artiste</div>';
}
async function loadAlbums(artist){
 const d=await(await fetch('/api/library/albums?artist='+encodeURIComponent(artist))).json();
 libAlbums=d.albums.sort((a,b)=>(a.year||9999)-(b.year||9999)||a.name.localeCompare(b.name));
 const col=document.getElementById('col-albums');col.innerHTML='';
 for(const al of libAlbums){
  const div=document.createElement('div');div.className='row'+(al.name===selAlbum?' sel':'');
  div.innerHTML=esc(al.name)+' <span class="dim">'+(al.year||'')+' · '+al.tracks+'p</span>'+
  '<a class="act" data-enq>+file</a>';
  div.onclick=e=>{
   if(e.target.dataset.enq!==undefined&&e.target.classList.contains('act')){
    enqueueAlbum(artist,al.name);return}
   selAlbum=al.name;loadAlbums(artist);loadLibTracks(artist,al.name);
  };
  col.appendChild(div);
 }
}
async function loadLibTracks(artist,album){
 const d=await(await fetch('/api/library/tracks?artist='+encodeURIComponent(artist)+'&album='+encodeURIComponent(album))).json();
 libTracks=d.tracks;
 const col=document.getElementById('col-tracks');col.innerHTML='';
 for(const t of libTracks){
  const div=document.createElement('div');div.className='row';
  div.innerHTML='<span class="idx">'+esc(t.track||'')+'</span>'+esc(t.title)+
  ' <span class="dim">'+fmt((t.duration_ms||0)/1000)+'</span>';
  div.title='Lecture album';
  div.onclick=()=>api('playalbum',{artist:artist,album:album,path:t.path});
  col.appendChild(div);
 }
}
function enqueueAlbum(artist,album){
 fetch('/api/library/tracks?artist='+encodeURIComponent(artist)+'&album='+encodeURIComponent(album))
 .then(r=>r.json()).then(d=>{api('playlistadd',{playlist:plSel,paths:d.tracks.map(t=>t.path)});
 alert(d.tracks.length+' pistes ajoutées à « '+plSel+' »')});
}

/* ---------- recherche ---------- */
let srchTimer=0;
document.getElementById('srchinput').oninput=e=>{
 clearTimeout(srchTimer);
 const q=e.target.value.trim();
 srchTimer=setTimeout(async()=>{
  if(!q){document.getElementById('srchres').innerHTML='';return}
  const d=await(await fetch('/api/library/search?q='+encodeURIComponent(q)+'&limit=100')).json();
  const res=document.getElementById('srchres');res.innerHTML='';
  for(const t of d.tracks){
   const div=document.createElement('div');div.className='prow';
   div.innerHTML='<span class="t">'+esc(t.title)+'</span><span class="dim">'+esc([t.artist,t.album].filter(Boolean).join(' — '))+'</span>'+
   '<a class="act" data-add>+file</a>';
   div.onclick=ev=>{
    if(ev.target.dataset.add!==undefined&&ev.target.classList.contains('act')){
     api('playlistadd',{playlist:plSel,path:t.path});return}
    if(t.albumartist||t.artist)api('playalbum',{artist:t.albumartist||t.artist,album:t.album,path:t.path});
   };
   res.appendChild(div);
  }
  if(!res.children.length)res.innerHTML='<div class="empty">aucun résultat</div>';
 },300);
};

loadPlaylists();
</script></body></html>
)HTML"};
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

void HttpServer::sendBinary(QTcpSocket* socket, int code, const QByteArray& contentType, const QByteArray& payload)
{
    QByteArray response;
    response += "HTTP/1.1 " + QByteArray::number(code) + " OK\r\n";
    response += "Content-Type: " + contentType + "\r\n";
    response += "Access-Control-Allow-Origin: *\r\n";
    // Artwork is immutable enough within a session — let UIs cache aggressively.
    response += "Cache-Control: max-age=3600\r\n";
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
