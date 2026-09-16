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

#include <core/player/playercontroller.h>
#include <core/track.h>
#include <utils/settings/settingsmanager.h>

#include <QJsonArray>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace {
constexpr auto VolumeKey = "Engine/OutputVolume"; // core-registered setting
} // namespace

RemoteController::RemoteController(const Fooyin::CorePluginContext& context, QObject* parent)
    : QObject{parent}
    , m_player{context.playerController}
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
    // Volume lives in a core-registered setting — subscribers get the new value.
    m_settings->subscribe(QLatin1String{VolumeKey}, this, [this](const QVariant& value) {
        emit event(u"volume"_s, {{u"volume"_s, value.toDouble()}});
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
    else if(cmd == "volume"_L1) {
        bool ok = false;
        const double v = args.value(u"value"_s).toDouble(&ok);
        if(!ok) return u"volume requires a numeric 'value'"_s;
        setVolume(v);
    }
    else if(cmd == "volumeup"_L1)   setVolume(volume() + 0.05);
    else if(cmd == "volumedown"_L1) setVolume(volume() - 0.05);
    else if(cmd == "mute"_L1)       setVolume(0.0);
    else return u"unknown command: "_s + command;
    return {};
}

QJsonObject RemoteController::currentTrackJson() const
{
    const Fooyin::Track track = m_player->currentTrack();
    if(!track.isValid()) {
        return {};
    }
    return {
        {u"title"_s,       track.title()},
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

QJsonObject RemoteController::statusJson() const
{
    return {
        {u"state"_s,    stateString(m_player->playState())},
        {u"position_ms"_s, static_cast<double>(m_player->currentPosition())},
        {u"seekable"_s, m_player->currentTrackSeekable()},
        {u"volume"_s,   volume()},
        {u"track"_s,    currentTrackJson()},
    };
}

double RemoteController::volume() const
{
    return m_settings->value(QLatin1String{VolumeKey}).toDouble();
}

void RemoteController::setVolume(double volume)
{
    m_settings->set(QLatin1String{VolumeKey}, std::clamp(volume, 0.0, 1.0));
}
