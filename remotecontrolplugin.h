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

#include <core/plugins/coreplugin.h>
#include <core/plugins/plugin.h>
#include <gui/plugins/guiplugin.h>

#include <QObject>

class QTimer;

class RemoteController;
class HttpServer;
class OscServer;
class OscEmitter;

namespace Fooyin {
class SettingsManager;
}

/*!
 * Remote Control plugin: exposes fooyin playback control over HTTP REST +
 * WebSocket and OSC (in/out). CorePlugin for the servers, GuiPlugin only to
 * register the settings page — no widgets.
 */
class RemoteControlPlugin : public QObject, public Fooyin::Plugin, public Fooyin::CorePlugin, public Fooyin::GuiPlugin
{
    Q_OBJECT
#ifdef FOOYIN_PLUGIN_IID
    Q_PLUGIN_METADATA(IID FOOYIN_PLUGIN_IID FILE "metadata.json")
#else
    Q_PLUGIN_METADATA(IID "org.fooyin.fooyin.plugin/1.0" FILE "metadata.json")
#endif
    Q_INTERFACES(Fooyin::Plugin)
    Q_INTERFACES(Fooyin::CorePlugin)
    Q_INTERFACES(Fooyin::GuiPlugin)

public:
    void initialise(const Fooyin::CorePluginContext& context) override;
    void initialise(const Fooyin::GuiPluginContext& context) override;
    void shutdown() override;

private:
    void applySettings();
    void scheduleReconfigure();

    Fooyin::SettingsManager* m_settings{nullptr};
    QTimer* m_reconfigureTimer{nullptr};
    RemoteController* m_controller{nullptr};
    HttpServer* m_http{nullptr};
    OscServer* m_oscIn{nullptr};
    OscEmitter* m_oscOut{nullptr};
};
