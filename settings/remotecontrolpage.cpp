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

#include "remotecontrolpage.h"

#include <utils/settings/settingsmanager.h>

#include <QCheckBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHostAddress>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace Fooyin::RemoteControl {
class RemoteControlPageWidget : public SettingsPageWidget
{
    Q_OBJECT

public:
    explicit RemoteControlPageWidget(SettingsManager* settings);

    void load() override;
    void apply() override;
    void reset() override;

    [[nodiscard]] QString validationError() const override;

private:
    void updateWidgetState();

    SettingsManager* m_settings;

    QCheckBox* m_httpEnabled;
    QLabel* m_httpPortLabel;
    QSpinBox* m_httpPort;
    QLabel* m_httpBindLabel;
    QLineEdit* m_httpBind;

    QCheckBox* m_oscInEnabled;
    QLabel* m_oscInPortLabel;
    QSpinBox* m_oscInPort;

    QCheckBox* m_oscOutEnabled;
    QLabel* m_oscOutHostLabel;
    QLineEdit* m_oscOutHost;
    QLabel* m_oscOutPortLabel;
    QSpinBox* m_oscOutPort;
};

RemoteControlPageWidget::RemoteControlPageWidget(SettingsManager* settings)
    : m_settings{settings}
    , m_httpEnabled{new QCheckBox(tr("Enable HTTP server"), this)}
    , m_httpPortLabel{new QLabel(tr("Port") + ":"_L1, this)}
    , m_httpPort{new QSpinBox(this)}
    , m_httpBindLabel{new QLabel(tr("Bind address") + ":"_L1, this)}
    , m_httpBind{new QLineEdit(this)}
    , m_oscInEnabled{new QCheckBox(tr("Enable OSC input"), this)}
    , m_oscInPortLabel{new QLabel(tr("UDP port") + ":"_L1, this)}
    , m_oscInPort{new QSpinBox(this)}
    , m_oscOutEnabled{new QCheckBox(tr("Enable OSC output"), this)}
    , m_oscOutHostLabel{new QLabel(tr("Target host") + ":"_L1, this)}
    , m_oscOutHost{new QLineEdit(this)}
    , m_oscOutPortLabel{new QLabel(tr("Target UDP port") + ":"_L1, this)}
    , m_oscOutPort{new QSpinBox(this)}
{
    m_httpPort->setRange(1, 65535);
    m_oscInPort->setRange(1, 65535);
    m_oscOutPort->setRange(1, 65535);
    m_httpBind->setPlaceholderText(u"0.0.0.0"_s);
    m_httpBind->setToolTip(tr("Use 127.0.0.1 to restrict access to this machine"));
    m_oscOutHost->setPlaceholderText(u"127.0.0.1"_s);

    auto* httpGroup  = new QGroupBox(tr("HTTP / WebSocket"), this);
    auto* httpLayout = new QGridLayout(httpGroup);

    int row = 0;
    httpLayout->addWidget(m_httpEnabled, row++, 0, 1, 2);
    httpLayout->addWidget(m_httpPortLabel, row, 0);
    httpLayout->addWidget(m_httpPort, row++, 1);
    httpLayout->addWidget(m_httpBindLabel, row, 0);
    httpLayout->addWidget(m_httpBind, row++, 1);
    httpLayout->setColumnStretch(1, 1);

    auto* oscInGroup  = new QGroupBox(tr("OSC input (control fooyin)"), this);
    auto* oscInLayout = new QGridLayout(oscInGroup);

    row = 0;
    oscInLayout->addWidget(m_oscInEnabled, row++, 0, 1, 2);
    oscInLayout->addWidget(m_oscInPortLabel, row, 0);
    oscInLayout->addWidget(m_oscInPort, row++, 1);
    oscInLayout->setColumnStretch(1, 1);

    auto* oscOutGroup  = new QGroupBox(tr("OSC output (notify external apps)"), this);
    auto* oscOutLayout = new QGridLayout(oscOutGroup);

    row = 0;
    oscOutLayout->addWidget(m_oscOutEnabled, row++, 0, 1, 2);
    oscOutLayout->addWidget(m_oscOutHostLabel, row, 0);
    oscOutLayout->addWidget(m_oscOutHost, row++, 1);
    oscOutLayout->addWidget(m_oscOutPortLabel, row, 0);
    oscOutLayout->addWidget(m_oscOutPort, row++, 1);
    oscOutLayout->setColumnStretch(1, 1);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(httpGroup);
    layout->addWidget(oscInGroup);
    layout->addWidget(oscOutGroup);
    layout->addStretch();

    QObject::connect(m_httpEnabled, &QCheckBox::toggled, this, &RemoteControlPageWidget::updateWidgetState);
    QObject::connect(m_oscInEnabled, &QCheckBox::toggled, this, &RemoteControlPageWidget::updateWidgetState);
    QObject::connect(m_oscOutEnabled, &QCheckBox::toggled, this, &RemoteControlPageWidget::updateWidgetState);

    updateWidgetState();
}

void RemoteControlPageWidget::updateWidgetState()
{
    const bool http = m_httpEnabled->isChecked();
    m_httpPortLabel->setEnabled(http);
    m_httpPort->setEnabled(http);
    m_httpBindLabel->setEnabled(http);
    m_httpBind->setEnabled(http);

    const bool oscIn = m_oscInEnabled->isChecked();
    m_oscInPortLabel->setEnabled(oscIn);
    m_oscInPort->setEnabled(oscIn);

    const bool oscOut = m_oscOutEnabled->isChecked();
    m_oscOutHostLabel->setEnabled(oscOut);
    m_oscOutHost->setEnabled(oscOut);
    m_oscOutPortLabel->setEnabled(oscOut);
    m_oscOutPort->setEnabled(oscOut);
}

void RemoteControlPageWidget::load()
{
    m_httpEnabled->setChecked(m_settings->value(u"RemoteControl/HttpEnabled"_s).toBool());
    m_httpPort->setValue(m_settings->value(u"RemoteControl/HttpPort"_s).toInt());
    m_httpBind->setText(m_settings->value(u"RemoteControl/HttpBind"_s).toString());
    m_oscInEnabled->setChecked(m_settings->value(u"RemoteControl/OscInEnabled"_s).toBool());
    m_oscInPort->setValue(m_settings->value(u"RemoteControl/OscInPort"_s).toInt());
    m_oscOutEnabled->setChecked(m_settings->value(u"RemoteControl/OscOutEnabled"_s).toBool());
    m_oscOutHost->setText(m_settings->value(u"RemoteControl/OscOutHost"_s).toString());
    m_oscOutPort->setValue(m_settings->value(u"RemoteControl/OscOutPort"_s).toInt());
    updateWidgetState();
}

void RemoteControlPageWidget::apply()
{
    m_settings->set(u"RemoteControl/HttpEnabled"_s, m_httpEnabled->isChecked());
    m_settings->set(u"RemoteControl/HttpPort"_s, m_httpPort->value());
    m_settings->set(u"RemoteControl/HttpBind"_s, m_httpBind->text().trimmed());
    m_settings->set(u"RemoteControl/OscInEnabled"_s, m_oscInEnabled->isChecked());
    m_settings->set(u"RemoteControl/OscInPort"_s, m_oscInPort->value());
    m_settings->set(u"RemoteControl/OscOutEnabled"_s, m_oscOutEnabled->isChecked());
    m_settings->set(u"RemoteControl/OscOutHost"_s, m_oscOutHost->text().trimmed());
    m_settings->set(u"RemoteControl/OscOutPort"_s, m_oscOutPort->value());
}

void RemoteControlPageWidget::reset()
{
    m_httpEnabled->setChecked(true);
    m_httpPort->setValue(8901);
    m_httpBind->setText(u"0.0.0.0"_s);
    m_oscInEnabled->setChecked(true);
    m_oscInPort->setValue(7710);
    m_oscOutEnabled->setChecked(false);
    m_oscOutHost->setText(u"127.0.0.1"_s);
    m_oscOutPort->setValue(7720);
    updateWidgetState();
}

QString RemoteControlPageWidget::validationError() const
{
    if(m_httpEnabled->isChecked() && QHostAddress{m_httpBind->text().trimmed()}.isNull()) {
        return tr("HTTP bind address is not a valid IP address");
    }
    if(m_oscOutEnabled->isChecked() && QHostAddress{m_oscOutHost->text().trimmed()}.isNull()) {
        return tr("OSC output host is not a valid IP address");
    }
    return {};
}

RemoteControlPage::RemoteControlPage(SettingsManager* settings, QObject* parent)
    : SettingsPage{settings->settingsDialog(), parent}
{
    setId("Fooyin.Page.Integrations.RemoteControl");
    setName(tr("General"));
    setCategory({tr("Integrations"), tr("Remote Control")});
    setWidgetCreator([settings] { return new RemoteControlPageWidget(settings); });
}
} // namespace Fooyin::RemoteControl

#include "remotecontrolpage.moc"
#include "moc_remotecontrolpage.cpp"
