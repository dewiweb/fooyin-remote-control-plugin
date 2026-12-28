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

#include "remotecontroller.h"

#include <core/coresettings.h>
#include <core/library/musiclibrary.h>
#include <core/player/playercontroller.h>
#include <core/playlist/playlisthandler.h>
#include <core/track.h>
#include <utils/settings/settingsmanager.h>

#include <QFileInfo>
#include <QJsonArray>

#include <algorithm>

using namespace Qt::StringLiterals;

RemoteController::RemoteController(const Fooyin::CorePluginContext& context, QObject* parent)
    : QObject{parent}
    , m_player{context.playerController}
    , m_playlists{context.playlistHandler}
    , m_library{context.library}
    , m_settings{context.settingsManager}
{
    connect(m_player, &Fooyin::PlayerController::playStateChanged, this,
            [this](Fooyin::Player::PlayState state, Fooyin::Player::PlayState) {
                emit event(u"state"_s, {{u"state"_s, stateString(state)}});
            });
    connect(m_player, &Fooyin::PlayerController::currentTrackChanged, this,
            [this](const Fooyin::Track&) { emit event(u"track"_s, currentTrackJson()); });
    connect(m_player, &Fooyin::PlayerController::positionChangedSeconds, this,
            [this](uint64_t seconds) { emit event(u"position"_s, {{u"seconds"_s, static_cast<double>(seconds)}}); });
    // Volume lives in a core-registered, Double-typed setting. The typed enum-key
    // subscribe is required: typed entries never emit settingChangedVariant, so a
    // string-key subscribe would never fire.
    m_settings->subscribe<Fooyin::Settings::Core::OutputVolume>(this, [this](double value) {
        emit event(u"volume"_s, {{u"volume"_s, value}});
    });
}

QString RemoteController::stateString(Fooyin::Player::PlayState state)
{
    switch(state) {
        case Fooyin::Player::PlayState::Playing: return u"playing"_s;
        case Fooyin::Player::PlayState::Paused:  return u"paused"_s;
        case Fooyin::Player::PlayState::Stopped: return u"stopped"_s;
        default: return u"unknown"_s;
    }
}

QString RemoteController::playModeString(Fooyin::Playlist::PlayModes mode)
{
    QStringList parts;
    if(mode & Fooyin::Playlist::RepeatPlaylist) parts << u"repeatplaylist"_s;
    if(mode & Fooyin::Playlist::RepeatAlbum)    parts << u"repeatalbum"_s;
    if(mode & Fooyin::Playlist::RepeatTrack)    parts << u"repeattrack"_s;
    if(mode & Fooyin::Playlist::ShuffleAlbums)  parts << u"shufflealbums"_s;
    if(mode & Fooyin::Playlist::ShuffleTracks)  parts << u"shuffletracks"_s;
    if(mode & Fooyin::Playlist::Random)         parts << u"random"_s;
    return parts.isEmpty() ? u"default"_s : parts.join(u'|');
}

QString RemoteController::execute(const QString& command, const QVariantMap& args)
{
    const QString cmd = command.toLower();
    if(cmd == "play"_L1)          m_player->play();
    else if(cmd == "pause"_L1)    m_player->pause();
    else if(cmd == "playpause"_L1 || cmd == "toggle"_L1) m_player->playPause();
    else if(cmd == "stop"_L1)     m_player->stop();
    else if(cmd == "next"_L1)     m_player->next();
    else if(cmd == "prev"_L1 || cmd == "previous"_L1) m_player->previous();
    else if(cmd == "random"_L1)   m_player->randomTrack();
    else if(cmd == "nextalbum"_L1)   m_player->nextAlbum();
    else if(cmd == "prevalbum"_L1 || cmd == "previousalbum"_L1) m_player->previousAlbum();
    else if(cmd == "seek"_L1) {
        const auto ms = args.value(u"ms"_s).toLongLong();
        if(ms < 0) return u"seek requires ms >= 0"_s;
        if(!m_player->currentTrackSeekable()) return u"current track not seekable"_s;
        m_player->seek(static_cast<uint64_t>(ms));
    }
    else if(cmd == "seekforward"_L1 || cmd == "seekbackward"_L1) {
        const auto ms = args.value(u"ms"_s, 10000).toLongLong();
        if(ms <= 0) return u"seek delta requires ms > 0"_s;
        if(!m_player->currentTrackSeekable()) return u"current track not seekable"_s;
        if(cmd == "seekforward"_L1) m_player->seekForward(static_cast<uint64_t>(ms));
        else                        m_player->seekBackward(static_cast<uint64_t>(ms));
    }
    else if(cmd == "volume"_L1) {
        bool ok = false;
        const double v = args.value(u"value"_s).toDouble(&ok);
        if(!ok) return u"volume requires a numeric 'value'"_s;
        setVolume(v);
    }
    else if(cmd == "volumeup"_L1)   setVolume(volume() + 0.05);
    else if(cmd == "volumedown"_L1) setVolume(volume() - 0.05);
    else if(cmd == "mute"_L1) {
        // Toggle semantics: remember the pre-mute level so a second mute restores it.
        const double current = volume();
        if(current > 0.0) {
            m_preMuteVolume = current;
            setVolume(0.0);
        } else {
            setVolume(m_preMuteVolume > 0.0 ? m_preMuteVolume : 1.0);
            m_preMuteVolume = 0.0;
        }
    }
    else if(cmd == "playmode"_L1) {
        static const QHash<QString, Fooyin::Playlist::PlayModes> modes = {
            {u"default"_s, Fooyin::Playlist::Default},
            {u"repeatplaylist"_s, Fooyin::Playlist::RepeatPlaylist},
            {u"repeatalbum"_s, Fooyin::Playlist::RepeatAlbum},
            {u"repeattrack"_s, Fooyin::Playlist::RepeatTrack},
            {u"repeat"_s, Fooyin::Playlist::RepeatPlaylist},
            {u"shufflealbums"_s, Fooyin::Playlist::ShuffleAlbums},
            {u"shuffletracks"_s, Fooyin::Playlist::ShuffleTracks},
            {u"shuffle"_s, Fooyin::Playlist::ShuffleTracks},
            {u"random"_s, Fooyin::Playlist::Random},
        };
        const QString modeName = args.value(u"mode"_s).toString().toLower();
        const auto it = modes.constFind(modeName);
        if(it == modes.constEnd()) return u"unknown playmode: "_s + modeName;
        m_player->setPlayMode(it.value());
    }
    else if(cmd == "playplaylist"_L1) {
        const QString name = args.value(u"name"_s).toString();
        Fooyin::Playlist* pl = m_playlists->playlistByName(name);
        if(!pl) return u"no such playlist: "_s + name;
        m_playlists->changeActivePlaylist(pl);
        m_player->startPlayback(pl);
    }
    else return u"unknown command: "_s + command;
    return {};
}

QJsonObject RemoteController::trackJson(const Fooyin::Track& track) const
{
    if(!track.isValid()) {
        return {};
    }
    // Untagged files have an empty title — fall back to the filename like
    // fooyin's playlist does, so remote UIs have something meaningful to show.
    QString title = track.title();
    if(title.isEmpty()) {
        title = QFileInfo{track.filepath()}.completeBaseName();
    }
    return {
        {u"title"_s,       title},
        {u"artist"_s,      track.artist()},
        {u"album"_s,       track.album()},
        {u"albumartist"_s, track.albumArtist()},
        {u"genre"_s,       track.genre()},
        {u"year"_s,        track.year()},
        {u"track"_s,       track.trackNumber()},
        {u"duration_ms"_s, static_cast<double>(track.duration())},
        {u"path"_s,        track.filepath()},
    };
}

QJsonObject RemoteController::currentTrackJson() const
{
    return trackJson(m_player->currentTrack());
}

QJsonObject RemoteController::playlistsJson() const
{
    QJsonArray list;
    const Fooyin::Playlist* active = m_playlists->activePlaylist();
    for(const Fooyin::Playlist* pl : m_playlists->playlists()) {
        list.append(QJsonObject{
            {u"name"_s, pl->name()},
            {u"index"_s, pl->index()},
            {u"tracks"_s, pl->trackCount()},
            {u"active"_s, pl == active},
        });
    }
    return {{u"playlists"_s, list}};
}

QJsonObject RemoteController::librarySearchJson(const QString& query, int limit) const
{
    QJsonArray list;
    if(query.isEmpty() || !m_library) {
        return {{u"tracks"_s, list}};
    }
    for(const Fooyin::Track& track : m_library->tracks()) {
        if(track.title().contains(query, Qt::CaseInsensitive)
           || track.artist().contains(query, Qt::CaseInsensitive)
           || track.album().contains(query, Qt::CaseInsensitive)
           || track.albumArtist().contains(query, Qt::CaseInsensitive)
           || track.filepath().contains(query, Qt::CaseInsensitive)) {
            list.append(trackJson(track));
            if(list.size() >= limit) break;
        }
    }
    return {{u"tracks"_s, list}, {u"count"_s, list.size()}};
}

QJsonObject RemoteController::statusJson() const
{
    const Fooyin::Playlist* active = m_playlists ? m_playlists->activePlaylist() : nullptr;
    return {
        {u"state"_s,    stateString(m_player->playState())},
        {u"position_ms"_s, static_cast<double>(m_player->currentPosition())},
        {u"seekable"_s, m_player->currentTrackSeekable()},
        {u"volume"_s,   volume()},
        {u"playmode"_s, playModeString(m_player->playMode())},
        {u"playlist"_s, active ? active->name() : QString{}},
        {u"track"_s,    currentTrackJson()},
    };
}

double RemoteController::volume() const
{
    return m_settings->value<Fooyin::Settings::Core::OutputVolume>();
}

void RemoteController::setVolume(double volume)
{
    m_settings->set<Fooyin::Settings::Core::OutputVolume>(std::clamp(volume, 0.0, 1.0));
}
