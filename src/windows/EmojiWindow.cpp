#define GDK_DISABLE_DEPRECATION_WARNINGS
#include "windows/EmojiWindow.hpp"

#include <gdk/x11/gdkx.h>
#include <X11/Xatom.h>

#include <gtkmm/dragsource.h>
#include <gtkmm/droptarget.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/eventcontrollerlegacy.h>
#include <gtkmm/gestureclick.h>
#include <gtkmm/windowhandle.h>
#include <glibmm/main.h>
#include <glibmm/spawn.h>

#include <algorithm>
#include <cctype>
#include <iostream>

#include "EmojiManager.hpp"
#include "PlatformUtils.hpp"
#include "SettingsManager.hpp"
#include "giomm.h"

namespace {
struct X11Rect {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
};

bool read_cardinal_property(Display *display, Window window, const char *name,
                            long offset, unsigned long length,
                            std::vector<long> &values) {
  const Atom atom = XInternAtom(display, name, True);
  if (atom == None)
    return false;

  Atom actual_type = None;
  int actual_format = 0;
  unsigned long items = 0;
  unsigned long bytes_after = 0;
  unsigned char *data = nullptr;
  const int result = XGetWindowProperty(
      display, window, atom, offset, static_cast<long>(length), False,
      XA_CARDINAL, &actual_type, &actual_format, &items, &bytes_after, &data);
  if (result != Success || data == nullptr)
    return false;

  const bool valid =
      actual_type == XA_CARDINAL && actual_format == 32 && items > 0;
  if (valid) {
    const long *long_values = reinterpret_cast<const long *>(data);
    values.assign(long_values, long_values + items);
  }
  XFree(data);
  return valid;
}

X11Rect intersect_rects(const X11Rect &a, const X11Rect &b) {
  const int left = std::max(a.x, b.x);
  const int top = std::max(a.y, b.y);
  const int right = std::min(a.x + a.width, b.x + b.width);
  const int bottom = std::min(a.y + a.height, b.y + b.height);
  if (right <= left || bottom <= top)
    return a;
  return {left, top, right - left, bottom - top};
}
} // namespace

EmojiWindow::EmojiWindow()
    : m_titlebar(Gtk::Orientation::HORIZONTAL),
      m_category_bar{Gtk::Orientation::HORIZONTAL} {
  set_title("Emojify");
  set_default_size(300, 400);
  set_hide_on_close(true);
  signal_close_request().connect(
      [this]() -> bool {
        hide_or_quit();
        return true;
      },
      false);
  create_titlebar();
  set_child(m_handle);

  auto controller = Gtk::EventControllerKey::create();
  controller->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);

  controller->signal_key_pressed().connect(
      [this](guint keyval, guint keycode, Gdk::ModifierType state) {
        if (keyval == GDK_KEY_Escape) {
          hide_or_quit();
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

  m_category_bar.set_spacing(0);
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
  recent_btn->signal_clicked().connect(
      [this]() { set_active_tab(TAB_RECENTS); });
  m_category_bar.append(*recent_btn);
  m_tab_buttons.push_back(recent_btn);

  auto favorites_btn = Gtk::make_managed<Gtk::Button>("⭐");
  favorites_btn->set_tooltip_text("Favorites");
  favorites_btn->set_has_frame(false);
  favorites_btn->add_css_class("category-btn");
  favorites_btn->signal_clicked().connect(
      [this]() { set_active_tab(TAB_FAVORITES); });
  m_category_bar.append(*favorites_btn);
  m_tab_buttons.push_back(favorites_btn);

  for (size_t i = 0; i < std::size(groups); i++) {
    auto& gm = groups[i];
    auto btn = Gtk::make_managed<Gtk::Button>(gm.icon);
    btn->set_tooltip_text(gm.tooltip);
    btn->set_has_frame(false);
    btn->add_css_class("category-btn");
    btn->signal_clicked().connect(
        [this, g = i]() { set_active_tab(TAB_GROUPS_START + g); });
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

  auto controllers = m_handle.observe_controllers();
  for (guint i = 0; i < controllers->get_n_items(); ++i) {
    auto object = controllers->get_object(i);
    if (auto drag = std::dynamic_pointer_cast<Gtk::GestureDrag>(object)) {
      m_window_drag_gesture = drag;
      break;
    }
  }

  auto drag_guard = Gtk::EventControllerLegacy::create();
  drag_guard->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
  drag_guard->signal_event().connect(
      [this](const Glib::RefPtr<const Gdk::Event>& event) {
        auto type = event->get_event_type();
        if (type == Gdk::Event::Type::BUTTON_PRESS ||
            type == Gdk::Event::Type::BUTTON_RELEASE) {
          m_emoji_drag_armed = false;
        } else if (type == Gdk::Event::Type::MOTION_NOTIFY &&
                   m_emoji_drag_armed && m_window_drag_gesture) {
          m_window_drag_gesture->reset();
        }
        return false;
      },
      false);
  m_handle.add_controller(drag_guard);

  m_context_popover.set_has_arrow(false);
  m_favorite_action_btn.set_has_frame(false);
  m_context_popover.set_child(m_favorite_action_btn);
  m_favorite_action_btn.signal_clicked().connect([this]() {
    if (!m_context_emoji)
      return;
    auto emoji = *m_context_emoji;
    m_context_emoji.reset();
    m_context_popover.popdown();
    if (m_context_popover.get_parent())
      m_context_popover.unparent();
    toggle_favorite(emoji);
  });

  EmojiManager::get_instance().set_language(
      SettingsManager::get_instance().get_emoji_language());
  m_language_setting_connection =
      SettingsManager::get_instance()
          .get_settings()
          ->signal_changed("emoji-language")
          .connect([this](const Glib::ustring &) {
            EmojiManager::get_instance().set_language(
                SettingsManager::get_instance().get_emoji_language());
            refresh_current_view();
          });

  signal_map().connect([this]() {
    Glib::signal_idle().connect_once([this]() {
      if (get_visible())
        apply_window_position();
      if (m_window_position_hidden) {
        Glib::signal_timeout().connect_once(
            [this]() {
              if (m_window_position_hidden) {
                set_opacity(1.0);
                m_window_position_hidden = false;
              }
            },
            16);
      }
    });
  });
  m_window_position_connection =
      SettingsManager::get_instance()
          .get_settings()
          ->signal_changed("window-position")
          .connect([this](const Glib::ustring &) {
            if (get_visible())
              apply_window_position();
          });

  EmojiManager::get_instance().load_recents();
  EmojiManager::get_instance().load_favorites();
  populate_grid_recent();
  m_search_entry.set_key_capture_widget(*this);
}

EmojiWindow::~EmojiWindow() {
  m_language_setting_connection.disconnect();
  m_window_position_connection.disconnect();
}

void EmojiWindow::prepare_window_position() {
  if (!PlatformUtils::is_x11_session() ||
      SettingsManager::get_instance().get_window_position() <= 0)
    return;

  set_opacity(0.0);
  m_window_position_hidden = true;
  Gtk::Widget::realize();
  apply_window_position(true);
}

void EmojiWindow::apply_window_position(bool set_initial_hint) {
  if (!PlatformUtils::is_x11_session())
    return;

  const int position = SettingsManager::get_instance().get_window_position();
  if (position <= 0)
    return;

  auto display = get_display();
  auto surface = get_surface();
  if (!display || !surface || !GDK_IS_X11_DISPLAY(display->gobj()))
    return;

  Display *xdisplay = gdk_x11_display_get_xdisplay(display->gobj());
  const ::Window xid = gdk_x11_surface_get_xid(surface->gobj());
  if (!xdisplay || xid == 0)
    return;

  const ::Window root = DefaultRootWindow(xdisplay);
  int pointer_x = 0;
  int pointer_y = 0;
  bool has_pointer = false;
  ::Window root_return = 0;
  ::Window child_return = 0;
  int window_x = 0;
  int window_y = 0;
  unsigned int mask = 0;
  has_pointer =
      XQueryPointer(xdisplay, root, &root_return, &child_return, &pointer_x,
                    &pointer_y, &window_x, &window_y, &mask) != False;

  GListModel *monitors = gdk_display_get_monitors(display->gobj());
  X11Rect monitor_rect;
  bool have_monitor = false;
  const guint monitor_count = g_list_model_get_n_items(monitors);
  for (guint i = 0; i < monitor_count; ++i) {
    GdkMonitor *monitor =
        GDK_MONITOR(g_list_model_get_item(monitors, i));
    if (!monitor)
      continue;
    GdkRectangle geometry;
    gdk_monitor_get_geometry(monitor, &geometry);
    g_object_unref(monitor);

    const X11Rect rect{geometry.x, geometry.y, geometry.width, geometry.height};
    if (!have_monitor) {
      monitor_rect = rect;
      have_monitor = true;
    }
    if (has_pointer && pointer_x >= rect.x &&
        pointer_x < rect.x + rect.width && pointer_y >= rect.y &&
        pointer_y < rect.y + rect.height) {
      monitor_rect = rect;
      break;
    }
  }
  if (!have_monitor)
    return;

  X11Rect work_area = monitor_rect;
  long desktop = 0;
  std::vector<long> values;
  if (read_cardinal_property(xdisplay, root, "_NET_CURRENT_DESKTOP", 0, 1,
                             values) &&
      !values.empty() && values[0] >= 0) {
    desktop = values[0];
  }
  if (read_cardinal_property(xdisplay, root, "_NET_WORKAREA", desktop * 4, 4,
                             values) &&
      values.size() >= 4) {
    const X11Rect wm_work_area{static_cast<int>(values[0]),
                               static_cast<int>(values[1]),
                               static_cast<int>(values[2]),
                               static_cast<int>(values[3])};
    work_area = intersect_rects(monitor_rect, wm_work_area);
  }

  int window_width = get_width();
  int window_height = get_height();
  if (window_width <= 1)
    window_width = 300;
  if (window_height <= 1)
    window_height = 400;

  constexpr int margin = 16;
  const int left = work_area.x + margin;
  const int right =
      work_area.x + work_area.width - window_width - margin;
  const int top = work_area.y + margin;
  const int bottom =
      work_area.y + work_area.height - window_height - margin;
  const int center_x =
      work_area.x + (work_area.width - window_width) / 2;
  const int center_y =
      work_area.y + (work_area.height - window_height) / 2;

  int x = left;
  int y = top;
  switch (position) {
  case 1:
    break;
  case 2:
    x = center_x;
    break;
  case 3:
    x = right;
    break;
  case 4:
    y = center_y;
    break;
  case 5:
    x = center_x;
    y = center_y;
    break;
  case 6:
    x = right;
    y = center_y;
    break;
  case 7:
    y = bottom;
    break;
  case 8:
    x = center_x;
    y = bottom;
    break;
  case 9:
    x = right;
    y = bottom;
    break;
  default:
    return;
  }

  const int max_x = std::max(work_area.x, work_area.x + work_area.width -
                                                window_width);
  const int max_y = std::max(work_area.y, work_area.y + work_area.height -
                                                window_height);
  x = std::clamp(x, work_area.x, max_x);
  y = std::clamp(y, work_area.y, max_y);

  if (set_initial_hint) {
    XSizeHints hints{};
    long supplied = 0;
    XGetWMNormalHints(xdisplay, xid, &hints, &supplied);
    hints.flags |= USPosition;
    hints.x = x;
    hints.y = y;
    XSetWMNormalHints(xdisplay, xid, &hints);
  }

  XMoveWindow(xdisplay, xid, x, y);
  XSync(xdisplay, False);
}

void EmojiWindow::capture_x11_target() {
  m_x11_target_window.clear();
  if (!PlatformUtils::is_x11_session() || !PlatformUtils::has_xdotool())
    return;

  std::string output;
  std::string error;
  int wait_status = 0;
  try {
    Glib::spawn_sync("", {"xdotool", "getactivewindow"},
                     Glib::SpawnFlags::SEARCH_PATH, {}, &output, &error,
                     &wait_status);
  } catch (const Glib::Error &) {
    return;
  }

  if (!g_spawn_check_wait_status(wait_status, nullptr))
    return;

  while (!output.empty() &&
         (output.back() == '\n' || output.back() == '\r' ||
          output.back() == ' ' || output.back() == '\t'))
    output.pop_back();

  if (output.empty() ||
      !std::all_of(output.begin(), output.end(),
                   [](unsigned char c) { return std::isdigit(c) != 0; }))
    return;

  m_x11_target_window = output;
}

void EmojiWindow::paste_x11(const std::string &text) {
  auto display = Gdk::Display::get_default();
  if (!display) {
    hide_or_quit();
    return;
  }

  display->get_clipboard()->set_text(text);

  if (!SettingsManager::get_instance().get_paste_on_select() ||
      !PlatformUtils::has_xdotool() || m_x11_target_window.empty()) {
    hide_or_quit();
    return;
  }

  const std::vector<std::string> args = {
      "xdotool",          "windowactivate", "--sync", m_x11_target_window,
      "key",              "--clearmodifiers", "ctrl+v"};

  Glib::Pid pid = 0;
  try {
    Glib::spawn_async(
        "", args,
        Glib::SpawnFlags::SEARCH_PATH | Glib::SpawnFlags::DO_NOT_REAP_CHILD, {},
        &pid);
  } catch (const Glib::Error &err) {
    g_warning("Failed to run xdotool: %s", err.what());
    hide_or_quit();
    return;
  }

  Glib::signal_child_watch().connect(
      [this](Glib::Pid child_pid, int) {
        Glib::spawn_close_pid(child_pid);
        Glib::signal_timeout().connect_once(
            [this]() { hide_or_quit(); }, 150);
      },
      pid);
}

void EmojiWindow::hide_or_quit() {
  if (SettingsManager::get_instance().get_run_in_background()) {
    hide();
    return;
  }
  if (auto app = get_application())
    app->quit();
  else
    hide();
}

void EmojiWindow::reset_data() {
  EmojiManager::get_instance().set_language(
      SettingsManager::get_instance().get_emoji_language());
  EmojiManager::get_instance().load_favorites();

  size_t target_tab = static_cast<size_t>(
      SettingsManager::get_instance().get_default_tab());
  if (target_tab >= m_tab_buttons.size())
    target_tab = TAB_RECENTS;
  if (target_tab == TAB_RECENTS &&
      EmojiManager::get_instance().get_recents().empty())
    target_tab = TAB_GROUPS_START;

  set_active_tab(target_tab);
  m_search_entry.set_text("");
  populate_current_tab();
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
  m_close_btn.signal_clicked().connect([this]() { hide_or_quit(); });
  m_titlebar.append(m_close_btn);

  handle->set_child(m_titlebar);
  set_titlebar(*handle);
}
void EmojiWindow::set_active_tab(size_t tab_index) {
  if (tab_index >= m_tab_buttons.size())
    return;
  currentTab = tab_index;

  for (size_t i = 0; i < m_tab_buttons.size(); ++i) {
    if (i == tab_index)
      m_tab_buttons[i]->add_css_class("category-btn--active");
    else
      m_tab_buttons[i]->remove_css_class("category-btn--active");
  }

  populate_current_tab();

  if (!m_buttons.empty())
    m_buttons[0]->grab_focus();
}

void EmojiWindow::populate_current_tab() {
  if (currentTab == TAB_RECENTS) {
    populate_grid_recent();
  } else if (currentTab == TAB_FAVORITES) {
    populate_grid_favorites();
  } else {
    size_t group_index = currentTab - TAB_GROUPS_START;
    if (group_index < std::size(groups))
      populate_grid_group(groups[group_index].group);
  }
}

void EmojiWindow::create_emoji_button(EmojiManager::EmojiEntry e, size_t col,
                                      size_t row, bool reorderable) {
  auto button =
      Gtk::make_managed<Gtk::Button>(EmojiManager::get_display_character(e));
  std::string tooltip =
      EmojiManager::get_instance().get_localized_description(e);
  if (EmojiManager::get_instance().is_favorite(e.character))
    tooltip += " ⭐";
  button->set_tooltip_text(tooltip);

  m_grid.attach(*button, col, row, 1, 1);
  button->add_css_class("emoji-btn");
  button->signal_clicked().connect([this, e]() { on_emoji_clicked(e); });

  auto secondary_click = Gtk::GestureClick::create();
  secondary_click->set_button(3);
  secondary_click->signal_pressed().connect(
      [this, e, button](int, double, double) {
        button->grab_focus();
        show_emoji_context_menu(e, *button);
      });
  button->add_controller(secondary_click);

  if (reorderable) {
    auto drag_arm = Gtk::EventControllerLegacy::create();
    drag_arm->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    drag_arm->signal_event().connect(
        [this](const Glib::RefPtr<const Gdk::Event>& event) {
          if (event->get_event_type() == Gdk::Event::Type::BUTTON_PRESS)
            m_emoji_drag_armed = true;
          return false;
        },
        false);
    button->add_controller(drag_arm);

    auto drag_source = Gtk::DragSource::create();
    Glib::Value<Glib::ustring> value;
    value.init(value.value_type());
    value.set(e.character);
    drag_source->set_content(Gdk::ContentProvider::create(value));
    drag_source->set_actions(Gdk::DragAction::MOVE);
    drag_source->signal_drag_end().connect(
        [this](const Glib::RefPtr<Gdk::Drag>&, bool) {
          m_emoji_drag_armed = false;
        },
        false);
    button->add_controller(drag_source);

    auto drop_target =
        Gtk::DropTarget::create(G_TYPE_STRING, Gdk::DragAction::MOVE);
    drop_target->signal_drop().connect(
        [this, e](const Glib::ValueBase &value, double, double) -> bool {
          if (currentTab != TAB_FAVORITES ||
              !G_VALUE_HOLDS_STRING(value.gobj()))
            return false;

          std::string source = g_value_get_string(value.gobj());
          auto &manager = EmojiManager::get_instance();
          if (!manager.move_favorite(source, e.character))
            return false;

          manager.save_favorites();
          Glib::signal_idle().connect_once([this]() {
            if (currentTab == TAB_FAVORITES)
              populate_grid_favorites();
          });
          return true;
        },
        false);
    button->add_controller(drop_target);
  }

  m_buttons.push_back(button);
}

void EmojiWindow::show_emoji_context_menu(const EmojiManager::EmojiEntry &e,
                                          Gtk::Widget &anchor) {
  m_context_emoji = e;
  bool is_favorite = EmojiManager::get_instance().is_favorite(e.character);
  m_favorite_action_btn.set_label(is_favorite ? "Remove from Favorites"
                                              : "Add to Favorites");

  if (m_context_popover.get_parent()) {
    m_context_popover.popdown();
    m_context_popover.unparent();
  }
  m_context_popover.set_parent(anchor);
  m_context_popover.popup();
}

void EmojiWindow::toggle_favorite(const EmojiManager::EmojiEntry &e) {
  auto &manager = EmojiManager::get_instance();
  if (manager.is_favorite(e.character))
    manager.remove_favorite(e.character);
  else
    manager.add_favorite(e);
  manager.save_favorites();

  if (currentTab == TAB_FAVORITES) {
    populate_grid_favorites();
    if (!m_buttons.empty())
      m_buttons[0]->grab_focus();
  }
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
void EmojiWindow::populate_grid_favorites() {
  clear_grid();

  auto favorites = EmojiManager::get_instance().get_favorites();

  size_t _col = 0;
  int columns = SettingsManager::get_instance().get_columns();

  for (auto& favorite : favorites) {
    int col = _col % columns;
    int row = _col / columns;
    create_emoji_button(favorite, col, row, true);
    _col++;
  }
}
void EmojiWindow::clear_grid() {
  if (m_context_popover.get_parent()) {
    m_context_popover.popdown();
    m_context_popover.unparent();
  }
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
    if (PlatformUtils::is_wayland_session()) {
      Glib::spawn_async("", {"wl-copy", "--", to_paste},
                        Glib::SpawnFlags::SEARCH_PATH);

      try {
        auto dbus =
            Gio::DBus::Connection::get_sync(Gio::DBus::BusType::SESSION);
        dbus->emit_signal(
            "/xyz/riothedev/EmojifyBridge", "xyz.riothedev.EmojifyBridge",
            "EmojiSelected", "",
            Glib::VariantContainerBase::create_tuple(
                {Glib::Variant<Glib::ustring>::create(to_paste)}));

        dbus->emit_signal(
            "/org/gnome/Shell/Extensions/EmojifyBridge",
            "org.gnome.Shell.Extensions.EmojifyBridge", "EmojiSelected", "",
            Glib::VariantContainerBase::create_tuple(
                {Glib::Variant<Glib::ustring>::create(to_paste)}));
      } catch (const Glib::Error &err) {
        g_warning("%s", err.what());
      }

      hide_or_quit();
    } else {
      paste_x11(to_paste);
    }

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
void EmojiWindow::refresh_current_view() {
  std::string query = m_search_entry.get_text();
  if (query.empty() || query.size() <= 1) {
    populate_current_tab();
    return;
  }
  render_search_results(EmojiManager::get_instance().find_by_query(query));
}

void EmojiWindow::on_search_changed() {
  std::string query = m_search_entry.get_text();
  m_search_entry.grab_focus();

  if (m_search_timeout)
    m_search_timeout.disconnect();
  if (m_render_idle)
    m_render_idle.disconnect();

  auto execute_logic = [this, query]() {
    if (query.empty() || query.size() <= 1) {
      populate_current_tab();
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