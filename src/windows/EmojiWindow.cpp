#include "windows/EmojiWindow.hpp"

#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/windowhandle.h>

#include <algorithm>
#include <iostream>

#include "EmojiManager.hpp"
#include "SettingsManager.hpp"
#include "giomm.h"

EmojiWindow::EmojiWindow()
    : m_titlebar(Gtk::Orientation::HORIZONTAL),
      m_category_bar{Gtk::Orientation::HORIZONTAL} {
  set_title("Emojify");
  set_default_size(300, 400);
  set_hide_on_close(true);
  create_titlebar();
  set_child(m_handle);

  auto controller = Gtk::EventControllerKey::create();
  controller->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);

  controller->signal_key_pressed().connect(
      [this](guint keyval, guint keycode, Gdk::ModifierType state) {
        if (keyval == GDK_KEY_Escape) {
          this->hide();
          return true;
        }

        if (keyval == GDK_KEY_Left || keyval == GDK_KEY_Right ||
            keyval == GDK_KEY_Up || keyval == GDK_KEY_Down) {
          auto* focus = get_focus();
          bool search_focused = false;
          for (auto* w = focus; w; w = w->get_parent()) {
            if (w == static_cast<Gtk::Widget*>(&m_search_entry)) {
              search_focused = true;
              break;
            }
          }

          if (search_focused && !m_buttons.empty()) {
            size_t target = 0;
            if (keyval == GDK_KEY_Right) {
              target = 1;
            } else if (keyval == GDK_KEY_Down) {
              target = SettingsManager::get_instance().get_columns();
            }
            if (target >= m_buttons.size())
              target = m_buttons.size() - 1;
            m_buttons[target]->grab_focus();
            return true;
          }
        }

        return false;
      },
      false);

  this->add_controller(controller);

  signal_hide().connect([this]() {
    if (m_settings_window)
      m_settings_window->hide();
  });

  m_scrolled_window.set_policy(Gtk::PolicyType::NEVER,
                               Gtk::PolicyType::AUTOMATIC);
  m_scrolled_window.set_expand(true);
  m_scrolled_window.set_propagate_natural_height(true);

  m_grid.set_column_spacing(5);
  m_grid.set_row_spacing(5);
  m_grid.set_margin(10);
  m_grid.set_column_homogeneous(true);
  // m_grid.set_row_homogeneous(true);

  m_grid.set_hexpand(true);
  m_grid.set_vexpand(false);
  m_scrolled_window.set_child(m_grid);

  m_category_bar.set_spacing(2);
  m_category_bar.set_margin(4);
  m_category_bar.add_css_class("category-bar");

  auto spacer_start = Gtk::make_managed<Gtk::Label>("");
  spacer_start->set_hexpand(true);
  m_category_bar.append(*spacer_start);

  auto recent_btn = Gtk::make_managed<Gtk::Button>("🕐");
  recent_btn->set_tooltip_text("Recently Used");
  recent_btn->set_has_frame(false);
  recent_btn->add_css_class("category-btn");
  recent_btn->add_css_class("category-btn--active");
  recent_btn->signal_clicked().connect([this]() { set_active_tab(0); });
  m_category_bar.append(*recent_btn);
  m_tab_buttons.push_back(recent_btn);

  for (size_t i = 0; i < std::size(groups); i++) {
    auto& gm = groups[i];
    auto btn = Gtk::make_managed<Gtk::Button>(gm.icon);
    btn->set_tooltip_text(gm.tooltip);
    btn->set_has_frame(false);
    btn->add_css_class("category-btn");
    btn->signal_clicked().connect([this, g = i]() { set_active_tab(g + 1); });
    btn->set_halign(Gtk::Align::CENTER);
    m_category_bar.append(*btn);
    m_tab_buttons.push_back(btn);
  }

  auto spacer_end = Gtk::make_managed<Gtk::Label>("");
  spacer_end->set_hexpand(true);
  m_category_bar.append(*spacer_end);

  m_category_bar.set_halign(Gtk::Align::FILL);
  m_category_bar.set_hexpand(true);

  auto main_vbox = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 0);
  main_vbox->append(m_scrolled_window);
  main_vbox->append(m_category_bar);
  main_vbox->set_margin(4);
  m_handle.set_child(*main_vbox);
  EmojiManager::get_instance().load_recents();
  populate_grid_recent();
  m_search_entry.set_key_capture_widget(*this);
}

void EmojiWindow::reset_data() {
  auto recents = EmojiManager::get_instance().get_recents();

  if (recents.empty()) {
    set_active_tab(1);
  } else {
    set_active_tab(0);
  }
  m_search_entry.set_text("");
  if (!m_buttons.empty())
    m_buttons[0]->grab_focus();
  else
    m_search_entry.grab_focus();
}

void EmojiWindow::create_titlebar() {
  auto handle = Gtk::make_managed<Gtk::WindowHandle>();

  m_titlebar.add_css_class("custom-header");
  m_titlebar.set_spacing(10);

  m_settings_btn.set_icon_name("emblem-system-symbolic");
  m_settings_btn.add_css_class("settings-btn");
  m_settings_btn.set_valign(Gtk::Align::CENTER);
  m_settings_btn.signal_clicked().connect([this]() { on_settings_clicked(); });
  m_titlebar.append(m_settings_btn);

  m_search_entry.set_placeholder_text("Search emojis...");
  m_search_entry.set_hexpand(true);
  m_search_entry.set_valign(Gtk::Align::CENTER);
  m_search_entry.signal_changed().connect(
      sigc::mem_fun(*this, &EmojiWindow::on_search_changed));

  m_search_entry.signal_activate().connect([this]() {
    if (m_buttons.empty())
      return;
    on_emoji_clicked(EmojiManager::get_instance().get_emoji_by_character(
        m_buttons[0]->get_label()));
  });

  m_titlebar.append(m_search_entry);

  m_close_btn.set_icon_name("window-close-symbolic");
  m_close_btn.add_css_class("close-btn");
  m_close_btn.set_valign(Gtk::Align::CENTER);
  m_close_btn.signal_clicked().connect([this]() { hide(); });
  m_titlebar.append(m_close_btn);

  handle->set_child(m_titlebar);
  set_titlebar(*handle);
}
void EmojiWindow::set_active_tab(size_t tab_index) {
  if (currentTab == tab_index)
    return;
  currentTab = tab_index;

  for (size_t i = 0; i < m_tab_buttons.size(); ++i) {
    if (i == tab_index)
      m_tab_buttons[i]->add_css_class("category-btn--active");
    else
      m_tab_buttons[i]->remove_css_class("category-btn--active");
  }

  if (tab_index == 0)
    populate_grid_recent();
  else
    populate_grid_group(groups[tab_index - 1].group);

  if (!m_buttons.empty())
    m_buttons[0]->grab_focus();
}

void EmojiWindow::create_emoji_button(EmojiManager::EmojiEntry e, size_t col,
                                      size_t row) {
  auto button =
      Gtk::make_managed<Gtk::Button>(EmojiManager::get_display_character(e));
  button->set_tooltip_text(e.description);

  m_grid.attach(*button, col, row, 1, 1);
  button->add_css_class("emoji-btn");
  button->signal_clicked().connect([this, e]() { on_emoji_clicked(e); });
  m_buttons.push_back(button);
}

void EmojiWindow::populate_grid_group(EmojiGroup group) {
  clear_grid();

  auto emojiList = EmojiManager::get_instance().get_all_emoji();
  auto [start, end] = EmojiManager::get_instance().get_group_range(group);

  size_t _col = 0;
  int columns = SettingsManager::get_instance().get_columns();

  for (int i = start; i < (int)end; ++i) {
    auto& e = emojiList[i];

    int col = _col % columns;
    int row = _col / columns;
    create_emoji_button(e, col, row);
    _col++;
  }
}
void EmojiWindow::populate_grid_recent() {
  clear_grid();

  auto recents = EmojiManager::get_instance().get_recents();

  size_t _col = 0;
  int columns = SettingsManager::get_instance().get_columns();

  for (auto& recent : recents) {
    int col = _col % columns;
    int row = _col / columns;
    create_emoji_button(recent, col, row);
    _col++;
  }
}
void EmojiWindow::clear_grid() {
  if (m_render_idle)
    m_render_idle.disconnect();
  m_pending_emojis.clear();
  m_pending_index = 0;

  for (auto&& btn : m_buttons) {
    btn->unparent();
  }
  m_buttons.clear();
  for (auto&& spacer : m_spacers) {
    spacer->unparent();
  }
  m_spacers.clear();

  int columns = SettingsManager::get_instance().get_columns();

  for (int col = 0; col < columns; ++col) {
    auto spacer = Gtk::make_managed<Gtk::Box>();
    spacer->set_hexpand(true);
    m_grid.attach(*spacer, col, 0, 1, 1);
    m_spacers.push_back(spacer);
  }
}
void EmojiWindow::render_search_results(
    std::vector<EmojiManager::EmojiEntry> emojis) {
  auto* focus = get_focus();
  bool grid_focused = false;
  size_t focused_index = 0;
  for (size_t i = 0; i < m_buttons.size(); ++i) {
    if (static_cast<Gtk::Widget*>(m_buttons[i]) == focus) {
      grid_focused = true;
      focused_index = i;
      break;
    }
  }

  clear_grid();
  m_pending_emojis = std::move(emojis);
  m_pending_columns = SettingsManager::get_instance().get_columns();

  render_next_batch();

  if (grid_focused && !m_buttons.empty()) {
    if (focused_index >= m_buttons.size())
      focused_index = m_buttons.size() - 1;
    m_buttons[focused_index]->grab_focus();
  }

  if (m_pending_index < m_pending_emojis.size()) {
    m_render_idle = Glib::signal_idle().connect([this]() {
      render_next_batch();
      return m_pending_index < m_pending_emojis.size();
    });
  }
}
void EmojiWindow::render_next_batch() {
  constexpr size_t BATCH_SIZE = 50;
  size_t end = std::min(m_pending_index + BATCH_SIZE, m_pending_emojis.size());

  for (; m_pending_index < end; ++m_pending_index) {
    int col = m_pending_index % m_pending_columns;
    int row = m_pending_index / m_pending_columns;
    create_emoji_button(m_pending_emojis[m_pending_index], col, row);
  }
}
void EmojiWindow::on_emoji_clicked(EmojiManager::EmojiEntry e) {
  EmojiManager::get_instance().save_as_recent(e);
  EmojiManager::get_instance().save_recents();

  static std::string to_paste = "";
  static sigc::connection connection;

  to_paste += EmojiManager::get_display_character(e);

  auto execute_logic = [this]() {
    const char* session_type = std::getenv("XDG_SESSION_TYPE");

    if (session_type && std::string(session_type) == "wayland") {
      Glib::spawn_async("", {"wl-copy", "--", to_paste},
                        Glib::SpawnFlags::SEARCH_PATH);
    } else {
      Gdk::Display::get_default()->get_clipboard()->set_text(to_paste);
    }

    try {
      auto dbus = Gio::DBus::Connection::get_sync(Gio::DBus::BusType::SESSION);
  dbus->emit_signal("/xyz/riothedev/EmojifyBridge",
                        "xyz.riothedev.EmojifyBridge", "EmojiSelected", "",
                        Glib::VariantContainerBase::create_tuple(
                            {Glib::Variant<Glib::ustring>::create(to_paste)}));
  
      dbus->emit_signal("/org/gnome/Shell/Extensions/EmojifyBridge",
                        "org.gnome.Shell.Extensions.EmojifyBridge",
                        "EmojiSelected", "",
                        Glib::VariantContainerBase::create_tuple(
                            {Glib::Variant<Glib::ustring>::create(to_paste)}));
    } catch (const Glib::Error& err) {
      g_warning("%s", err.what());
    }

    hide();
    to_paste = "";
    return false;
  };

  if (connection)
    connection.disconnect();
  if (!SettingsManager::get_instance().get_multi_emoji()) {
    execute_logic();
  } else {
    connection = Glib::signal_timeout().connect(
        [execute_logic]() { return execute_logic(); },
        SettingsManager::get_instance().get_timeout_ms());
  }
}
void EmojiWindow::on_search_changed() {
  std::string query = m_search_entry.get_text();
  std::transform(query.begin(), query.end(), query.begin(), ::tolower);
  m_search_entry.grab_focus();

  if (m_search_timeout)
    m_search_timeout.disconnect();
  if (m_render_idle)
    m_render_idle.disconnect();

  auto execute_logic = [this, query]() {
    if (query.empty() || query.size() <= 1) {
      if (currentTab == 0)
        populate_grid_recent();
      else
        populate_grid_group(groups[currentTab - 1].group);
      return false;
    }

    std::vector<EmojiManager::EmojiEntry> found_emojis =
        EmojiManager::get_instance().find_by_query(query);

    render_search_results(std::move(found_emojis));

    return false;
  };

  if (query.empty() || query.size() <= 1) {
    execute_logic();
    return;
  }

  m_search_timeout = Glib::signal_timeout().connect(
      [execute_logic]() { return execute_logic(); }, 75);
}

void EmojiWindow::on_settings_clicked() {
  if (!m_settings_window) {
    m_settings_window = std::make_unique<SettingsWindow>();
    m_settings_window->set_transient_for(*this);
    m_settings_window->set_hide_on_close(true);
  }
  m_settings_window->present();
}