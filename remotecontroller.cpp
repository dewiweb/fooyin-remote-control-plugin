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
#include <core/engine/audioloader.h>
#include <core/library/musiclibrary.h>
#include <core/player/playercontroller.h>
#include <core/playlist/playlist.h>
#include <core/playlist/playlisthandler.h>
#include <core/track.h>
#include <utils/settings/settingsmanager.h>

#include <QDir>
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
    , m_audioLoader{context.audioLoader}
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

    if(m_library) {
        auto invalidate = [this]() { invalidateLibraryIndex(); };
        connect(m_library, &Fooyin::MusicLibrary::tracksAdded, this, invalidate);
        connect(m_library, &Fooyin::MusicLibrary::tracksUpdated, this, invalidate);
        connect(m_library, &Fooyin::MusicLibrary::tracksDeleted, this, invalidate);
        connect(m_library, &Fooyin::MusicLibrary::tracksLoaded, this, invalidate);
    }
}

void RemoteController::invalidateLibraryIndex()
{
    m_libraryIndexDirty = true;
    emit event(u"library"_s, {{u"changed"_s, true}});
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
    else if(cmd == "playindex"_L1) {
        const QString name = args.value(u"playlist"_s).toString();
        Fooyin::Playlist* pl = name.isEmpty() ? m_playlists->activePlaylist()
                                              : m_playlists->playlistByName(name);
        if(!pl) return u"no such playlist: "_s + name;
        const int index = args.value(u"index"_s).toInt();
        const auto trackRef = pl->playlistTrack(index);
        if(!trackRef.has_value()) return u"no track at index "_s + QString::number(index);
        if(m_playlists->activePlaylist() != pl) {
            m_playlists->changeActivePlaylist(pl);
        }
        m_player->changeCurrentTrack(*trackRef, {.reason      = Fooyin::Player::AdvanceReason::ManualSelection,
                                                 .userInitiated = true});
        // changeCurrentTrack selects the track but does not start a stopped engine —
        // click-to-play semantics mean the user expects playback right now.
        if(m_player->playState() != Fooyin::Player::PlayState::Playing) {
            m_player->play();
        }
    }
    else if(cmd == "playalbum"_L1) {
        // Album-context playback: fooyin playback is playlist-centric, so playing
        // library content goes through a dedicated "Remote" playlist — created on
        // first use, replaced on every playalbum. 'path' picks the start track.
        const QString artist = args.value(u"artist"_s).toString();
        const QString album = args.value(u"album"_s).toString();
        if(m_libraryIndexDirty) {
            buildLibraryIndex();
        }
        Fooyin::TrackList albumTracks;
        const auto albumsIt = m_libraryIndex.constFind(artist);
        if(albumsIt != m_libraryIndex.constEnd()) {
            albumTracks = albumsIt->value(album);
        }
        if(albumTracks.empty()) return u"no such album: "_s + artist + u" — "_s + album;

        static const QString remoteName = u"Remote"_s;
        Fooyin::Playlist* pl = m_playlists->playlistByName(remoteName);
        if(!pl) {
            pl = m_playlists->createNewPlaylist(remoteName);
        }
        if(!pl) return u"could not create Remote playlist"_s;
        m_playlists->clearPlaylistTracks(pl->id());
        m_playlists->appendToPlaylist(pl->id(), albumTracks);
        m_playlists->changeActivePlaylist(pl);

        int startIndex = 0;
        const QString wantedPath = args.value(u"path"_s).toString();
        if(!wantedPath.isEmpty()) {
            for(int i = 0; i < static_cast<int>(albumTracks.size()); ++i) {
                if(albumTracks.at(static_cast<size_t>(i)).filepath() == wantedPath) {
                    startIndex = i;
                    break;
                }
            }
        }
        const auto trackRef = pl->playlistTrack(startIndex);
        if(!trackRef.has_value()) return u"could not resolve start track"_s;
        m_player->changeCurrentTrack(*trackRef, {.reason      = Fooyin::Player::AdvanceReason::ManualSelection,
                                                 .userInitiated = true});
        if(m_player->playState() != Fooyin::Player::PlayState::Playing) {
            m_player->play();
        }
    }
    else if(cmd == "playlistcreate"_L1) {
        const QString name = args.value(u"name"_s).toString().trimmed();
        if(name.isEmpty()) return u"playlistcreate requires a name"_s;
        if(m_playlists->playlistByName(name)) return u"playlist already exists: "_s + name;
        m_playlists->createNewPlaylist(name);
    }
    else if(cmd == "playlistdelete"_L1) {
        const QString name = args.value(u"name"_s).toString();
        Fooyin::Playlist* pl = m_playlists->playlistByName(name);
        if(!pl) return u"no such playlist: "_s + name;
        m_playlists->removePlaylist(pl->id());
    }
    else if(cmd == "playlistrename"_L1) {
        const QString from = args.value(u"from"_s).toString();
        const QString to = args.value(u"to"_s).toString().trimmed();
        Fooyin::Playlist* pl = m_playlists->playlistByName(from);
        if(!pl) return u"no such playlist: "_s + from;
        if(to.isEmpty()) return u"playlistrename requires a non-empty 'to'"_s;
        m_playlists->renamePlaylist(pl->id(), to);
    }
    else if(cmd == "playlistadd"_L1) {
        // Enqueue library tracks at the end of a playlist. Accepts either a
        // single 'path' or a 'paths' array (JSON body) — matched by filepath.
        const QString name = args.value(u"playlist"_s).toString();
        Fooyin::Playlist* pl = name.isEmpty() ? m_playlists->activePlaylist()
                                              : m_playlists->playlistByName(name);
        if(!pl) return u"no such playlist: "_s + name;
        QStringList wanted;
        if(const QString single = args.value(u"path"_s).toString(); !single.isEmpty()) {
            wanted << single;
        }
        const QVariant pathsVar = args.value(u"paths"_s);
        if(pathsVar.metaType().id() == QMetaType::QVariantList || pathsVar.metaType().id() == QMetaType::QStringList) {
            wanted << pathsVar.toStringList();
        }
        if(wanted.isEmpty()) return u"playlistadd requires 'path' or 'paths'"_s;
        if(!m_library) return u"library unavailable"_s;
        Fooyin::TrackList toAdd;
        for(const Fooyin::Track& track : m_library->tracks()) {
            if(wanted.contains(track.filepath())) {
                toAdd.push_back(track);
            }
        }
        if(toAdd.empty()) return u"no library tracks matched"_s;
        m_playlists->appendToPlaylist(pl->id(), toAdd);
    }
    else if(cmd == "playlistremove"_L1) {
        const QString name = args.value(u"playlist"_s).toString();
        Fooyin::Playlist* pl = name.isEmpty() ? m_playlists->activePlaylist()
                                              : m_playlists->playlistByName(name);
        if(!pl) return u"no such playlist: "_s + name;
        std::vector<int> indexes;
        if(args.contains(u"index"_s)) {
            indexes.push_back(args.value(u"index"_s).toInt());
        }
        const QVariant indexesVar = args.value(u"indexes"_s);
        if(indexesVar.metaType().id() == QMetaType::QVariantList || indexesVar.metaType().id() == QMetaType::QStringList) {
            for(const QVariant& v : indexesVar.toList()) {
                indexes.push_back(v.toInt());
            }
        }
        if(indexes.empty()) return u"playlistremove requires 'index' or 'indexes'"_s;
        m_playlists->removePlaylistTracks(pl->id(), indexes);
    }
    else if(cmd == "playlistclear"_L1) {
        const QString name = args.value(u"playlist"_s).toString();
        Fooyin::Playlist* pl = name.isEmpty() ? m_playlists->activePlaylist()
                                              : m_playlists->playlistByName(name);
        if(!pl) return u"no such playlist: "_s + name;
        m_playlists->clearPlaylistTracks(pl->id());
    }
    else return u"unknown command: "_s + command;
    return {};
}

QString RemoteController::displayTitle(const Fooyin::Track& track)
{
    // Untagged files have an empty title — fall back to the filename like
    // fooyin's playlist does, so remote UIs have something meaningful to show.
    if(const QString title = track.title(); !title.isEmpty()) {
        return title;
    }
    return QFileInfo{track.filepath()}.completeBaseName();
}

QJsonObject RemoteController::trackJson(const Fooyin::Track& track) const
{
    if(!track.isValid()) {
        return {};
    }
    return {
        {u"title"_s,       displayTitle(track)},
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

QJsonObject RemoteController::playlistTracksJson(const QString& playlistName, int offset, int limit) const
{
    Fooyin::Playlist* pl = playlistName.isEmpty() ? m_playlists->activePlaylist()
                                                  : m_playlists->playlistByName(playlistName);
    if(!pl) {
        return {{u"tracks"_s, QJsonArray{}}, {u"error"_s, u"no such playlist"_s}};
    }

    const auto& allTracks = pl->tracks();
    const int total = static_cast<int>(allTracks.size());
    const Fooyin::PlaylistTrack playing = m_playlists->currentTrack();
    const bool samePlaylist = playing.isValid() && playing.playlistId == pl->id();

    QJsonArray list;
    const int end = std::min(total, offset + limit);
    for(int i = std::max(0, offset); i < end; ++i) {
        const Fooyin::Track& track = allTracks.at(static_cast<size_t>(i));
        QJsonObject entry = trackJson(track);
        entry.insert(u"index"_s, i);
        entry.insert(u"playing"_s, samePlaylist && playing.indexInPlaylist == i);
        list.append(entry);
    }
    return {
        {u"tracks"_s, list},
        {u"total"_s, total},
        {u"offset"_s, std::max(0, offset)},
        {u"playlist"_s, pl->name()},
    };
}

void RemoteController::buildLibraryIndex() const
{
    m_libraryIndex.clear();
    if(m_library) {
        for(const Fooyin::Track& track : m_library->tracks()) {
            if(!track.isValid()) {
                continue;
            }
            QString artist = track.albumArtist();
            if(artist.isEmpty()) {
                artist = track.artist();
            }
            if(artist.isEmpty()) {
                artist = u"?"_s;
            }
            QString album = track.album();
            if(album.isEmpty()) {
                album = u"?"_s;
            }
            m_libraryIndex[artist][album].push_back(track);
        }
    }
    // Order each album's tracks by disc then track number (numeric-aware),
    // matching how mosaic and fooyin sort album contents.
    for(auto& albums : m_libraryIndex) {
        for(auto& tracks : albums) {
            std::sort(tracks.begin(), tracks.end(), [](const Fooyin::Track& a, const Fooyin::Track& b) {
                const auto discA = a.discNumber().toInt();
                const auto discB = b.discNumber().toInt();
                if(discA != discB) {
                    return discA < discB;
                }
                const auto numA = a.trackNumber().toInt();
                const auto numB = b.trackNumber().toInt();
                if(numA != numB) {
                    return numA < numB;
                }
                return a.filepath() < b.filepath();
            });
        }
    }
    m_libraryIndexDirty = false;
}

QJsonObject RemoteController::libraryArtistsJson() const
{
    if(m_libraryIndexDirty) {
        buildLibraryIndex();
    }
    QJsonArray list;
    for(auto it = m_libraryIndex.constBegin(); it != m_libraryIndex.constEnd(); ++it) {
        list.append(QJsonObject{{u"name"_s, it.key()}, {u"albums"_s, static_cast<double>(it.value().size())}});
    }
    return {{u"artists"_s, list}, {u"count"_s, list.size()}};
}

QJsonObject RemoteController::libraryAlbumsJson(const QString& artist) const
{
    if(m_libraryIndexDirty) {
        buildLibraryIndex();
    }
    QJsonArray list;
    const auto albums = m_libraryIndex.constFind(artist);
    if(albums != m_libraryIndex.constEnd()) {
        for(auto it = albums->constBegin(); it != albums->constEnd(); ++it) {
            int year = 0;
            if(!it.value().empty()) {
                year = it.value().front().year();
            }
            list.append(QJsonObject{
                {u"name"_s, it.key()},
                {u"tracks"_s, static_cast<double>(it.value().size())},
                {u"year"_s, year},
                {u"firsttrack"_s, it.value().empty() ? QString{} : it.value().front().filepath()},
            });
        }
    }
    return {{u"albums"_s, list}, {u"count"_s, list.size()}};
}

QJsonObject RemoteController::libraryTracksJson(const QString& artist, const QString& album) const
{
    if(m_libraryIndexDirty) {
        buildLibraryIndex();
    }
    QJsonArray list;
    const auto albums = m_libraryIndex.constFind(artist);
    if(albums != m_libraryIndex.constEnd()) {
        const auto tracks = albums->constFind(album);
        if(tracks != albums->constEnd()) {
            int index = 0;
            for(const Fooyin::Track& track : tracks.value()) {
                QJsonObject entry = trackJson(track);
                entry.insert(u"index"_s, index++);
                list.append(entry);
            }
        }
    }
    return {{u"tracks"_s, list}, {u"count"_s, list.size()}};
}

QByteArray RemoteController::artworkForPath(const QString& path, QByteArray* mime)
{
    if(path.isEmpty()) {
        return {};
    }
    if(m_artworkCache.size() > 500) {
        m_artworkCache.clear(); // crude bound — covers rarely change within a session
    }
    if(m_artworkCache.contains(path)) {
        const QByteArray cached = m_artworkCache.value(path);
        if(cached.startsWith("\xFF\xD8\xFF")) {
            *mime = "image/jpeg";
        } else if(cached.startsWith("\x89PNG")) {
            *mime = "image/png";
        }
        return cached;
    }

    QByteArray data;
    // Resolve the track to read its embedded cover first — this is what
    // fooyin's readers support natively and covers most tagged libraries.
    Fooyin::Track found;
    if(m_library) {
        for(const Fooyin::Track& track : m_library->tracks()) {
            if(track.filepath() == path) {
                found = track;
                break;
            }
        }
    }
    if(found.isValid() && m_audioLoader) {
        data = m_audioLoader->readTrackCover(found, Fooyin::Track::Cover::Front);
    }
    // Fall back to well-known cover files sitting next to the track.
    if(data.isEmpty()) {
        const QDir dir = QFileInfo{path}.absoluteDir();
        static const QStringList names
            = {u"cover"_s, u"front"_s, u"folder"_s, u"album"_s, u"coverart"_s, u"albumart"_s};
        static const QStringList exts = {u"jpg"_s, u"jpeg"_s, u"png"_s, u"webp"_s};
        for(const QString& name : names) {
            for(const QString& ext : exts) {
                for(const QString& candidateExt : {ext, ext.toUpper()}) {
                    const QString candidate = dir.absoluteFilePath(name + u'.' + candidateExt);
                    if(QFile::exists(candidate)) {
                        QFile file{candidate};
                        if(file.open(QIODevice::ReadOnly) && file.size() < 32LL * 1024 * 1024) {
                            data = file.readAll();
                        }
                        break;
                    }
                }
                if(!data.isEmpty()) break;
            }
            if(!data.isEmpty()) break;
        }
    }

    if(data.startsWith("\xFF\xD8\xFF")) {
        *mime = "image/jpeg";
    } else if(data.startsWith("\x89PNG")) {
        *mime = "image/png";
    } else if(data.startsWith("RIFF") && data.mid(8, 4) == "WEBP") {
        *mime = "image/webp";
    } else if(!data.isEmpty()) {
        *mime = "image/jpeg"; // most cover payloads are jpeg — browsers sniff anyway
    }
    m_artworkCache.insert(path, data);
    return data;
}

QByteArray RemoteController::artworkForCurrent(QByteArray* mime)
{
    const Fooyin::Track track = m_player->currentTrack();
    if(!track.isValid()) {
        return {};
    }
    return artworkForPath(track.filepath(), mime);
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
