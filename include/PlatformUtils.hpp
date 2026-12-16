#pragma once

#include <glib.h>

namespace PlatformUtils {
inline bool is_wayland_session() {
  const char *session_type = g_getenv("XDG_SESSION_TYPE");
  return session_type != nullptr && g_strcmp0(session_type, "wayland") == 0;
}

inline bool is_x11_session() { return !is_wayland_session(); }

inline bool has_xdotool() {
  gchar *path = g_find_program_in_path("xdotool");
  const bool found = path != nullptr;
  g_free(path);
  return found;
}
} // namespace PlatformUtils
