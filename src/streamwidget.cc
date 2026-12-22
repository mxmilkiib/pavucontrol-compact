/***
  This file is part of pavucontrol.

  Copyright 2006-2008 Lennart Poettering
  Copyright 2009 Colin Guthrie

  pavucontrol is free software; you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 2 of the License, or
  (at your option) any later version.

  pavucontrol is distributed in the hope that it will be useful, but
  WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
  General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with pavucontrol. If not, see <http://www.gnu.org/licenses/>.
***/

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "streamwidget.h"
#include "mainwindow.h"
#include "channelwidget.h"

#include "i18n.h"

/*** StreamWidget ***/
StreamWidget::StreamWidget(BaseObjectType* cobject, const Glib::RefPtr<Gtk::Builder>& x) :
    MinimalStreamWidget(cobject),
    mpMainWindow(NULL) {

    /* MinimalStreamWidget member variables. */
    channelsVBox = x->get_widget<Gtk::Box>("streamChannelsVBox");
    nameLabel = x->get_widget<Gtk::Label>("streamNameLabel");
    boldNameLabel = x->get_widget<Gtk::Label>("streamBoldNameLabel");
    iconImage = x->get_widget<Gtk::Image>("streamIconImage");

    lockToggleButton = x->get_widget<Gtk::ToggleButton>("streamLockToggleButton");
    muteToggleButton = x->get_widget<Gtk::ToggleButton>("streamMuteToggleButton");
    directionLabel = x->get_widget<Gtk::Label>("directionLabel");
    deviceComboBox = x->get_widget<Gtk::ComboBox>("deviceComboBox");
    deviceComboBox->add_css_class("streamdevice");

    deviceComboStore = Gtk::ListStore::create(deviceComboColumns);
    deviceComboBox->set_model(deviceComboStore);

    /* The pixbuf binding must stand alone: binding icon-name alongside it
     * stops either from rendering in the deprecated cell renderer. Rows whose
     * pixbuf failed to rasterize simply show no icon. */
    auto iconCell = Gtk::make_managed<Gtk::CellRendererPixbuf>();
    deviceComboBox->pack_start(*iconCell, false);
    deviceComboBox->add_attribute(*iconCell, "pixbuf", deviceComboColumns.iconPixbuf);
    iconCell->property_xpad().set_value(0);

    auto textCell = Gtk::make_managed<Gtk::CellRendererText>();
    deviceComboBox->pack_start(*textCell, true);
    deviceComboBox->add_attribute(*textCell, "text", deviceComboColumns.text);
    textCell->property_ellipsize().set_value(Pango::EllipsizeMode::END);
    textCell->property_xalign().set_value(1.0);

    muteToggleButton->signal_clicked().connect(sigc::mem_fun(*this, &StreamWidget::onMuteToggleButton));
    lockToggleButton->signal_clicked().connect(sigc::mem_fun(*this, &StreamWidget::onLockToggleButton));
    deviceComboBox->signal_changed().connect(sigc::mem_fun(*this, &StreamWidget::onDeviceComboBoxChanged));
    deviceComboBox->property_popup_shown().signal_changed().connect(sigc::mem_fun(*this, &StreamWidget::updateDeviceComboBoxTextAlignment));

    for (unsigned i = 0; i < PA_CHANNELS_MAX; i++)
        channelWidgets[i] = NULL;
}

void StreamWidget::init(MainWindow* mainWindow) {
    mpMainWindow = mainWindow;

    MinimalStreamWidget::init();
}

void StreamWidget::addKillMenu(const char* killLabel) {
    auto gesture = Gtk::GestureClick::create();
    gesture->set_button(3);
    gesture->set_exclusive(true);
    gesture->signal_pressed().connect(sigc::mem_fun(*this, &StreamWidget::onContextTriggerEvent));
    this->add_controller(gesture);

    const std::string actionName = "kill", groupName="streamwidget";
    auto action = Gio::SimpleAction::create(actionName);
    action->set_enabled(true);
    action->signal_activate().connect(sigc::mem_fun(*this, &StreamWidget::onKill));

    auto group = Gio::SimpleActionGroup::create();
    group->add_action(action);

    insert_action_group(groupName, group);

    auto menuModel = Gio::Menu::create();
    menuModel->append(killLabel, groupName + "." + actionName);
    contextMenu.set_menu_model(menuModel);
    contextMenu.set_parent(*this);
}


void StreamWidget::onContextTriggerEvent(gint n_press, gdouble x, gdouble y) {
    if (n_press == 1) {
        contextMenu.set_pointing_to(Gdk::Rectangle {(int) x, (int) y, 0 , 0});
        contextMenu.popup();
    }
}

void StreamWidget::setChannelMap(const pa_channel_map &m, bool can_decibel) {
    channelMap = m;

    ChannelWidget::create(this, m, can_decibel, channelWidgets);

    for (int i = 0; i < m.channels; i++) {
        ChannelWidget *cw = channelWidgets[i];
        channelsVBox->prepend(*cw);
        cw->unreference();
    }

    channelWidgets[m.channels-1]->setBaseVolume(PA_VOLUME_NORM);

    lockToggleButton->set_sensitive(m.channels > 1);
    hideLockedChannels(lockToggleButton->get_active());
}

void StreamWidget::setVolume(const pa_cvolume &v, bool force) {
    g_assert(v.channels == channelMap.channels);

    volume = v;

    if (timeoutConnection.empty() || force) { /* do not update the volume when a volume change is still in flux */
        for (int i = 0; i < volume.channels; i++)
            channelWidgets[i]->setVolume(volume.values[i]);
    }
}

void StreamWidget::updateChannelVolume(int channel, pa_volume_t v) {
    pa_cvolume n;
    g_assert(channel < volume.channels);

    n = volume;
    if (lockToggleButton->get_active()) {
        for (int i = 0; i < n.channels; i++)
            n.values[i] = v;
    } else
        n.values[channel] = v;

    setVolume(n, true);

    if (timeoutConnection.empty())
        timeoutConnection = Glib::signal_timeout().connect(sigc::mem_fun(*this, &StreamWidget::timeoutEvent), 100);
}

void StreamWidget::hideLockedChannels(bool hide) {
    for (int i = 0; i < channelMap.channels - 1; i++)
        channelWidgets[i]->set_visible(!hide);

    channelWidgets[channelMap.channels - 1]->channelLabel->set_visible(!hide);
}

void StreamWidget::onMuteToggleButton() {

    lockToggleButton->set_sensitive(!muteToggleButton->get_active());

    for (int i = 0; i < channelMap.channels; i++)
        channelWidgets[i]->set_sensitive(!muteToggleButton->get_active());
}

void StreamWidget::onLockToggleButton() {
    hideLockedChannels(lockToggleButton->get_active());
}

bool StreamWidget::timeoutEvent() {
    executeVolumeUpdate();
    return false;
}

void StreamWidget::executeVolumeUpdate() {
}

void StreamWidget::onKill(const Glib::VariantBase& parameter) {
}

void StreamWidget::updateDeviceComboBoxTextAlignment() {
    const bool popupShown = deviceComboBox->property_popup_shown().get_value();
    const float alignment = popupShown ? 0.0f : 1.0f;

    for (auto cell : deviceComboBox->get_cells()) {
        auto textCell = dynamic_cast<Gtk::CellRendererText*>(cell);
        if (!textCell)
            continue;

        textCell->property_xalign().set_value(alignment);

        /* The width cap is for the closed button. Rows in the open popup
         * measure at their natural width so full device names show. */
        if (popupShown) {
            textCell->property_width().set_value(-1);
            textCell->property_width_chars().set_value(-1);
            textCell->property_max_width_chars().set_value(-1);
        } else if (deviceComboWidthPixels > 0) {
            textCell->property_width().set_value(deviceComboWidthPixels);
        }
    }

    auto model = deviceComboBox->get_model();
    if (model) {
        auto rows = model->children();
        for (auto iter = rows.begin(); iter != rows.end(); ++iter)
            model->row_changed(model->get_path(iter), iter);
    }
}

void StreamWidget::onDeviceComboBoxChanged() {
}

/* Rasterizes an icon's large-size file at menu size. Themes like breeze ship
 * colored artwork only at big sizes and monochrome glyphs at menu sizes, so
 * the colored variant never surfaces through a plain icon-name lookup. The
 * svg rasterizes crisply at any target size. A null pixbuf leaves the cell
 * rendering no icon. The artwork sits at the left of a wider canvas so the
 * transparent pixels space the icon off the following text. */
static Glib::RefPtr<Gdk::Pixbuf> loadColoredIconPixbuf(const Glib::ustring &iconName, int targetSize) {
    static std::map<std::string, Glib::RefPtr<Gdk::Pixbuf>> cache;
    const std::string key = iconName + ":" + std::to_string(targetSize);

    auto cached = cache.find(key);
    if (cached != cache.end())
        return cached->second;

    Glib::RefPtr<Gdk::Pixbuf> pixbuf;

    /* Symbolic files carry no colors of their own; rasterizing them directly
     * bypasses the theme recoloring, so those stay unfilled. */
    if (!iconName.empty() && iconName.find("-symbolic") == Glib::ustring::npos) {
        auto theme = Gtk::IconTheme::get_for_display(Gdk::Display::get_default());
        auto paintable = theme->lookup_icon(iconName, 64, 1, Gtk::TextDirection::NONE, Gtk::IconLookupFlags::NONE);

        if (paintable) {
            auto file = paintable->get_file();

            if (file) {
                try {
                    auto artwork = Gdk::Pixbuf::create_from_file(file->get_path(), targetSize, targetSize);

                    if (artwork) {
                        constexpr int rightSpacing = 5;
                        pixbuf = Gdk::Pixbuf::create(Gdk::Colorspace::RGB, true, 8, targetSize + rightSpacing, targetSize);
                        pixbuf->fill(0x00000000);
                        artwork->copy_area(0, 0, targetSize, targetSize, pixbuf, 0, 0);
                    }
                } catch (const Glib::Error&) {
                }
            }
        }
    }

    cache[key] = pixbuf;
    return pixbuf;
}

void StreamWidget::deviceComboAppend(const Glib::ustring &id, const Glib::ustring &text, const Glib::ustring &icon) {
    auto row = *(deviceComboStore->append());
    row[deviceComboColumns.id] = id;
    row[deviceComboColumns.text] = text;
    row[deviceComboColumns.icon] = icon;
    row[deviceComboColumns.iconPixbuf] = loadColoredIconPixbuf(icon, 22);
}

void StreamWidget::deviceComboRemoveAll() {
    deviceComboStore->clear();
}

void StreamWidget::deviceComboSetActiveId(const Glib::ustring &id) {
    for (auto iter = deviceComboStore->children().begin(); iter != deviceComboStore->children().end(); ++iter) {
        if ((*iter)[deviceComboColumns.id] == id) {
            deviceComboBox->set_active(iter);
            return;
        }
    }
    deviceComboBox->unset_active();
}

Glib::ustring StreamWidget::deviceComboGetActiveId() {
    auto iter = deviceComboBox->get_active();
    if (!iter)
        return {};
    return (*iter)[deviceComboColumns.id];
}

Glib::ustring StreamWidget::deviceComboGetActiveText() {
    auto iter = deviceComboBox->get_active();
    if (!iter)
        return {};
    return (*iter)[deviceComboColumns.text];
}
