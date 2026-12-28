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
#include "settings/remotecontrolpage.h"

#include <utils/settings/settingsmanager.h>

#include <QDebug>
#include <QTimer>

using namespace Qt::StringLiterals;

Q_LOGGING_CATEGORY(lcRemoteControl, "fy.remotecontrol", QtInfoMsg)

namespace {
QLatin1StringView constexpr HttpEnabledKey{"RemoteControl/HttpEnabled"};
QLatin1StringView constexpr HttpPortKey{"RemoteControl/HttpPort"};
QLatin1StringView constexpr HttpBindKey{"RemoteControl/HttpBind"};
QLatin1StringView constexpr OscInEnabledKey{"RemoteControl/OscInEnabled"};
QLatin1StringView constexpr OscInPortKey{"RemoteControl/OscInPort"};
QLatin1StringView constexpr OscOutEnabledKey{"RemoteControl/OscOutEnabled"};
QLatin1StringView constexpr OscOutHostKey{"RemoteControl/OscOutHost"};
QLatin1StringView constexpr OscOutPortKey{"RemoteControl/OscOutPort"};
} // namespace

void RemoteControlPlugin::initialise(const Fooyin::CorePluginContext& context)
{
    m_settings = context.settingsManager;

    m_settings->createSetting(HttpEnabledKey, true);
    m_settings->createSetting(HttpPortKey, 8901);
    m_settings->createSetting(HttpBindKey, u"0.0.0.0"_s);
    m_settings->createSetting(OscInEnabledKey, true);
    m_settings->createSetting(OscInPortKey, 7710);
    m_settings->createSetting(OscOutEnabledKey, false);
    m_settings->createSetting(OscOutHostKey, u"127.0.0.1"_s);
    m_settings->createSetting(OscOutPortKey, 7720);

    m_controller = new RemoteController(context, this);

    applySettings();

    // Applying the settings dialog writes several keys in a row — coalesce the
    // resulting notifications into a single server restart.
    m_reconfigureTimer = new QTimer(this);
    m_reconfigureTimer->setSingleShot(true);
    m_reconfigureTimer->setInterval(300);
    QObject::connect(m_reconfigureTimer, &QTimer::timeout, this, &RemoteControlPlugin::applySettings);

    for(QLatin1StringView key : {HttpEnabledKey, HttpPortKey, HttpBindKey, OscInEnabledKey, OscInPortKey,
                                 OscOutEnabledKey, OscOutHostKey, OscOutPortKey}) {
        m_settings->subscribe(key, this, [this](const QVariant&) { scheduleReconfigure(); });
    }
}

void RemoteControlPlugin::initialise(const Fooyin::GuiPluginContext& /*context*/)
{
    // The settings dialog controller only exists once the GUI is up, so the
    // page cannot be registered from the core initialise.
    new Fooyin::RemoteControl::RemoteControlPage(m_settings, this);
}

void RemoteControlPlugin::scheduleReconfigure()
{
    if(m_reconfigureTimer) {
        m_reconfigureTimer->start();
    }
}

void RemoteControlPlugin::applySettings()
{
    delete m_http;
    m_http = nullptr;
    delete m_oscIn;
    m_oscIn = nullptr;
    delete m_oscOut;
    m_oscOut = nullptr;

    if(m_settings->value(HttpEnabledKey).toBool()) {
        const quint16 port = static_cast<quint16>(m_settings->value(HttpPortKey).toInt());
        const QString bind = m_settings->value(HttpBindKey).toString();
        QHostAddress bindAddr{bind};
        if(bindAddr.isNull()) {
            qCWarning(lcRemoteControl) << "[RemoteControl] Invalid HttpBind:" << bind << "- using 0.0.0.0";
            bindAddr = QHostAddress::Any;
        }
        m_http = new HttpServer(m_controller, bindAddr, port, this);
    }

    if(m_settings->value(OscInEnabledKey).toBool()) {
        const quint16 port = static_cast<quint16>(m_settings->value(OscInPortKey).toInt());
        m_oscIn = new OscServer(m_controller, port, this);
    }

    if(m_settings->value(OscOutEnabledKey).toBool()) {
        const QString host   = m_settings->value(OscOutHostKey).toString();
        const quint16 port   = static_cast<quint16>(m_settings->value(OscOutPortKey).toInt());
        m_oscOut = new OscEmitter(m_controller, QHostAddress{host}, port, this);
    }
}

void RemoteControlPlugin::shutdown()
{
    // Children are QObjects parented to this — deleted with the plugin object.
}
