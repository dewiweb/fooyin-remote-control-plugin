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

#include "remotecontrolplugin.h"

#include "remotelogging.h"

#include "httpserver.h"
#include "oscemitter.h"
#include "oscserver.h"
#include "remotecontroller.h"

#include <utils/settings/settingsmanager.h>

#include <QDebug>

using namespace Qt::StringLiterals;

Q_LOGGING_CATEGORY(lcRemoteControl, "fy.remotecontrol", QtInfoMsg)

void RemoteControlPlugin::initialise(const Fooyin::CorePluginContext& context)
{
    auto* settings = context.settingsManager;

    settings->createSetting(u"RemoteControl/HttpEnabled"_s, true);
    settings->createSetting(u"RemoteControl/HttpPort"_s, 8901);
    settings->createSetting(u"RemoteControl/HttpBind"_s, u"0.0.0.0"_s);
    settings->createSetting(u"RemoteControl/OscInEnabled"_s, true);
    settings->createSetting(u"RemoteControl/OscInPort"_s, 7710);
    settings->createSetting(u"RemoteControl/OscOutEnabled"_s, false);
    settings->createSetting(u"RemoteControl/OscOutHost"_s, u"127.0.0.1"_s);
    settings->createSetting(u"RemoteControl/OscOutPort"_s, 7720);

    m_controller = new RemoteController(context, this);

    if(settings->value(u"RemoteControl/HttpEnabled"_s).toBool()) {
        const quint16 port = static_cast<quint16>(settings->value(u"RemoteControl/HttpPort"_s).toInt());
        const QString bind = settings->value(u"RemoteControl/HttpBind"_s).toString();
        QHostAddress bindAddr{bind};
        if(bindAddr.isNull()) {
            qCWarning(lcRemoteControl) << "[RemoteControl] Invalid HttpBind:" << bind << "- using 0.0.0.0";
            bindAddr = QHostAddress::Any;
        }
        m_http = new HttpServer(m_controller, bindAddr, port, this);
    }

    if(settings->value(u"RemoteControl/OscInEnabled"_s).toBool()) {
        const quint16 port = static_cast<quint16>(settings->value(u"RemoteControl/OscInPort"_s).toInt());
        m_oscIn = new OscServer(m_controller, port, this);
    }

    if(settings->value(u"RemoteControl/OscOutEnabled"_s).toBool()) {
        const QString host = settings->value(u"RemoteControl/OscOutHost"_s).toString();
        const quint16 port = static_cast<quint16>(settings->value(u"RemoteControl/OscOutPort"_s).toInt());
        m_oscOut = new OscEmitter(m_controller, QHostAddress{host}, port, this);
    }
}

void RemoteControlPlugin::shutdown()
{
    // Children are QObjects parented to this — deleted with the plugin object.
}
