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

#include <core/player/playerdefs.h>
#include <core/plugins/coreplugincontext.h>

#include <QJsonObject>
#include <QObject>

/*!
 * Shared command dispatcher: HTTP and OSC both translate their requests into
 * commands executed here against PlayerController / PlaylistHandler /
 * SettingsManager, and player events are re-emitted as `event()` for
 * WS/OSC broadcast.
 *
 * Commands: play, pause, playpause, stop, next, prev, random, nextalbum,
 * prevalbum, mute, volumeup, volumedown,
 *           seek <ms:int>, seekforward/seekbackward <ms:int>,
 *           volume <0.0-1.0:float>,
 *           playmode <name:str>   (default|repeatplaylist|repeatalbum|
 *                                  repeattrack|shufflealbums|shuffletracks|random)
 *           playplaylist <name:str>
 */
class RemoteController : public QObject
{
    Q_OBJECT

public:
    explicit RemoteController(const Fooyin::CorePluginContext& context, QObject* parent = nullptr);

    /*! Execute a command. Returns an error string, empty on success. */
    QString execute(const QString& command, const QVariantMap& args = {});

    /*! Full player status as JSON. */
    QJsonObject statusJson() const;
    /*! Current track metadata as JSON (empty object when nothing plays). */
    QJsonObject currentTrackJson() const;
    /*! All playlists (name, index, track count, active flag). */
    QJsonObject playlistsJson() const;
    /*! Metadata of the tracks whose title/artist/album/path contain @p query. */
    QJsonObject librarySearchJson(const QString& query, int limit = 50) const;

    double volume() const;
    void setVolume(double volume);

Q_SIGNALS:
    /*! Player event for broadcast: name + JSON payload. */
    void event(const QString& name, const QJsonObject& payload);

private:
    static QString stateString(Fooyin::Player::PlayState state);
    static QString playModeString(Fooyin::Playlist::PlayModes mode);
    QJsonObject trackJson(const Fooyin::Track& track) const;

    double m_preMuteVolume{0.0};

    Fooyin::PlayerController* m_player{nullptr};
    Fooyin::PlaylistHandler* m_playlists{nullptr};
    Fooyin::MusicLibrary* m_library{nullptr};
    Fooyin::SettingsManager* m_settings{nullptr};
};
