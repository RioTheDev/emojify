#include <EmojiManager.hpp>
#include <SettingsManager.hpp>
#include <adwaita.h>
#include <gtkmm/application.h>
#include <gtkmm/cssprovider.h>
#include <windows/EmojiWindow.hpp>

namespace {
Glib::RefPtr<Gtk::Application> g_app;
EmojiWindow *g_window = nullptr;
bool g_holding_for_background = false;

void sync_background_hold() {
  bool should_hold =
      SettingsManager::get_instance().get_run_in_background();
  if (!should_hold && g_window && g_window->get_visible())
    should_hold = true;

  if (should_hold && !g_holding_for_background) {
    g_app->hold();
    g_holding_for_background = true;
  } else if (!should_hold && g_holding_for_background) {
    g_app->release();
    g_holding_for_background = false;
  }
}
} // namespace

void on_app_activate(Glib::RefPtr<Gtk::Application> app) {
  if (!g_window) {
    EmojiManager::get_instance().load_binary();
    g_window = new EmojiWindow();
    app->add_window(*g_window);
    g_window->property_visible().signal_changed().connect(
        []() { sync_background_hold(); });
  }
  if (!g_window->get_visible()) {
    g_window->capture_x11_target();
    g_window->prepare_window_position();
  }
  g_window->reset_data();
  g_window->present();
}
void apply_styles() {
  auto css_provider = Gtk::CssProvider::create();

  css_provider->load_from_resource("/xyz/riothedev/emojify/data/css/style.css");

  Gtk::StyleContext::add_provider_for_display(
      Gdk::Display::get_default(), css_provider,
      GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}
int main(int argc, char *argv[]) {
  adw_init();
  g_app = Gtk::Application::create("xyz.riothedev.emojify");

  g_app->signal_startup().connect([app = g_app]() {
    apply_styles();
    SettingsManager::get_instance()
        .get_settings()
        ->signal_changed("run-in-background")
        .connect([](const Glib::ustring &) { sync_background_hold(); });
    sync_background_hold();
  });
  g_app->signal_activate().connect(
      [app = g_app]() { on_app_activate(app); });

  return g_app->run(argc, argv);
}
