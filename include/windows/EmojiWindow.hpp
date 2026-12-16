#pragma once

#include "EmojiManager.hpp"
#include "windows/SettingsWindow.hpp"
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/gesturedrag.h>
#include <gtkmm/grid.h>
#include <gtkmm/popover.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/searchentry.h>
#include <gtkmm/window.h>
#include <optional>
#include <sigc++/sigc++.h>
#include <vector>
class EmojiWindow : public Gtk::Window {
public:
  EmojiWindow();
  virtual ~EmojiWindow();
  void reset_data();
  void capture_x11_target();
  void prepare_window_position();

protected:
  void create_titlebar();
  void change_category();
  struct GroupMeta {
    EmojiGroup group;
    const char *icon;
    const char *tooltip;
  };
  static constexpr EmojiWindow::GroupMeta groups[] = {
      {EmojiGroup::SmileysEmotion, "😀", "Smileys & Emotion"},
      {EmojiGroup::PeopleBody, "👋", "People & Body"},
      {EmojiGroup::AnimalsNature, "🐶", "Animals & Nature"},
      {EmojiGroup::FoodDrink, "🍎", "Food & Drink"},
      {EmojiGroup::TravelPlaces, "✈️", "Travel & Places"},
      {EmojiGroup::Activities, "⚽", "Activities"},
      {EmojiGroup::Objects, "💡", "Objects"},
      {EmojiGroup::Symbols, "❤️", "Symbols"},
      {EmojiGroup::Flags, "🏁", "Flags"},
  };
  static constexpr size_t TAB_RECENTS = 0;
  static constexpr size_t TAB_FAVORITES = 1;
  static constexpr size_t TAB_GROUPS_START = 2;
  size_t currentTab = 0;

  Gtk::Box m_titlebar;
  Gtk::Button m_close_btn;
  Gtk::Button m_settings_btn;
  Gtk::SearchEntry m_search_entry;
  Gtk::Popover m_context_popover;
  Gtk::Button m_favorite_action_btn;
  std::optional<EmojiManager::EmojiEntry> m_context_emoji;

  Gtk::ScrolledWindow m_scrolled_window;
  Gtk::Grid m_grid;
  std::vector<Gtk::Button *> m_buttons;
  std::vector<Gtk::Box *> m_spacers;
  std::unique_ptr<SettingsWindow> m_settings_window;
  Gtk::Box m_category_bar;
  std::vector<Gtk::Button *> m_tab_buttons;
  Gtk::WindowHandle m_handle;
  Glib::RefPtr<Gtk::GestureDrag> m_window_drag_gesture;
  bool m_emoji_drag_armed = false;
  std::string m_x11_target_window;
  bool m_window_position_hidden = false;
  sigc::connection m_language_setting_connection;
  sigc::connection m_window_position_connection;
  sigc::connection m_search_timeout;
  sigc::connection m_render_idle;
  std::vector<EmojiManager::EmojiEntry> m_pending_emojis;
  size_t m_pending_index = 0;
  int m_pending_columns = 0;
  void hide_or_quit();
  void refresh_current_view();
  void set_active_tab(size_t tab_index);
  void populate_current_tab();
  void populate_grid_recent();
  void populate_grid_favorites();
  void clear_grid();
  void populate_grid_group(EmojiGroup group);
  void show_emoji_context_menu(const EmojiManager::EmojiEntry &e,
                               Gtk::Widget &anchor);
  void toggle_favorite(const EmojiManager::EmojiEntry &e);
  void render_search_results(std::vector<EmojiManager::EmojiEntry> emojis);
  void render_next_batch();
  void create_emoji_button(EmojiManager::EmojiEntry e, size_t col, size_t row,
                           bool reorderable = false);
  void on_search_changed();
  void on_settings_clicked();
  void apply_window_position(bool set_initial_hint = false);
  void paste_x11(const std::string &text);
  void on_emoji_clicked(EmojiManager::EmojiEntry e);
};
