#include <EmojiManager.hpp>
#include <SettingsManager.hpp>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <giomm.h>
#include <sstream>
EmojiManager::EmojiManager() {}
static std::filesystem::path get_cache_path() {
  return "/xyz/riothedev/emojify/data/emoji/emoji_data.bin";
}
static std::string get_languages_resource_path() {
  return "/xyz/riothedev/emojify/data/emoji/languages.txt";
}
static std::string get_locale_resource_path(const std::string &code) {
  return "/xyz/riothedev/emojify/data/emoji/locales/" + code + ".bin";
}
static std::string trim_ascii(const std::string &text) {
  const auto begin = text.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos)
    return {};
  const auto end = text.find_last_not_of(" \t\r\n");
  return text.substr(begin, end - begin + 1);
}
static std::string normalize_search_text(const std::string &text) {
  if (text.empty())
    return {};
  gchar *normalized =
      g_utf8_normalize(text.c_str(), -1, G_NORMALIZE_DEFAULT_COMPOSE);
  if (!normalized)
    return text;
  gchar *folded = g_utf8_casefold(normalized, -1);
  g_free(normalized);
  if (!folded)
    return text;
  gchar *final_normalized =
      g_utf8_normalize(folded, -1, G_NORMALIZE_DEFAULT_COMPOSE);
  std::string result = final_normalized ? final_normalized : folded;
  g_free(final_normalized);
  g_free(folded);
  return result;
}
static bool ascii_iequals(const std::string &a, const std::string &b) {
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) !=
        std::tolower(static_cast<unsigned char>(b[i])))
      return false;
  }
  return true;
}
static std::filesystem::path get_user_data_path(const char *filename) {
  const char *xdg = std::getenv("XDG_DATA_HOME");
  if (xdg)
    return std::filesystem::path(xdg) / "emojify" / filename;

  const char *home = std::getenv("HOME");
  if (home)
    return std::filesystem::path(home) / ".local/share/emojify" / filename;

  g_warning("Neither XDG_DATA_HOME nor HOME is set");
  return "";
}
static std::filesystem::path get_recents_path() {
  return get_user_data_path("recents.txt");
}
static std::filesystem::path get_favorites_path() {
  return get_user_data_path("favorites.txt");
}

bool EmojiManager::load_binary() {
  emoji_db.clear();
  emoji_index_by_character.clear();
  group_ranges = {};
  try {
    auto bytes = Gio::Resource::lookup_data_global(get_cache_path());

    gsize total_size = 0;
    const uint8_t *data_ptr =
        static_cast<const uint8_t *>(bytes->get_data(total_size));

    if (!data_ptr || total_size == 0) {
      return false;
    }

    const uint8_t *cursor = data_ptr;
    const uint8_t *end = data_ptr + total_size;

    auto read_raw = [&](void *dest, size_t size) {
      if (cursor + size > end)
        return false;
      std::memcpy(dest, cursor, size);
      cursor += size;
      return true;
    };

    uint32_t numElements = 0;

    if (!read_raw(&numElements, sizeof(numElements)))
      return false;
    auto readString = [&](auto &str) {
      uint16_t len = 0;
      if (!read_raw(&len, sizeof(len)))
        return false;

      if (len > 0) {
        if (cursor + len > end)
          return false;
        str.assign(reinterpret_cast<const char *>(cursor), len);
        cursor += len;
      }
      return true;
    };

    emoji_db.reserve(numElements);
    for (uint32_t i = 0; i < numElements; ++i) {
      EmojiEntry emoji;

      if (!readString(emoji.character)) {
        g_print("FAIL at character, entry %d\n", i);
        break;
      }
      if (!readString(emoji.description)) {
        g_print("FAIL at description, entry %d\n", i);
        break;
      }
      uint8_t g = 0;
      if (!read_raw(&g, 1)) {
        g_print("FAIL at group, entry %d\n", i);
        break;
      }
      emoji.group = static_cast<EmojiGroup>(g);

      if (!readString(emoji.keywords)) {
        g_print("FAIL at keywords, entry %d\n", i);
        break;
      }
      uint8_t variant_count = 0;
      if (!read_raw(&variant_count, 1))
        break;

      for (uint8_t v = 0; v < variant_count; v++) {
        uint8_t tone_index = 0;
        if (!read_raw(&tone_index, 1))
          break;
        std::string seq;
        if (!readString(seq))
          break;
        emoji.variants.push_back({tone_index, seq});
      }

      emoji_db.push_back(std::move(emoji));
    }

    emoji_index_by_character.reserve(emoji_db.size());
    for (size_t i = 0; i < emoji_db.size(); ++i)
      emoji_index_by_character[emoji_db[i].character] = i;

    load_languages();
    localized.clear();
    current_language = "en";
    rebuild_localized_data();
    return true;

  } catch (const Glib::Error &ex) {
    g_warning("Resource Load Error: %s", ex.what());
    return false;
  }
}

void EmojiManager::load_languages() {
  languages.clear();
  try {
    auto bytes = Gio::Resource::lookup_data_global(get_languages_resource_path());
    gsize total_size = 0;
    const char *data =
        static_cast<const char *>(bytes->get_data(total_size));
    if (data && total_size > 0) {
      std::istringstream stream(std::string(data, total_size));
      std::string line;
      while (std::getline(stream, line)) {
        line = trim_ascii(line);
        auto sep = line.find('|');
        if (sep == std::string::npos)
          continue;
        std::string code = trim_ascii(line.substr(0, sep));
        std::string label = trim_ascii(line.substr(sep + 1));
        if (!code.empty() && !label.empty())
          languages.push_back({code, label});
      }
    }
  } catch (const Glib::Error &ex) {
    g_warning("Languages Load Error: %s", ex.what());
  }

  if (languages.empty())
    languages.push_back({"en", "English"});
}

bool EmojiManager::load_locale_data(
    const std::string &code, std::vector<LocalizedEmoji> &out) const {
  try {
    auto bytes =
        Gio::Resource::lookup_data_global(get_locale_resource_path(code));
    gsize total_size = 0;
    const uint8_t *data_ptr =
        static_cast<const uint8_t *>(bytes->get_data(total_size));
    if (!data_ptr || total_size < 8 || std::memcmp(data_ptr, "EML1", 4) != 0)
      return false;

    const uint8_t *cursor = data_ptr + 4;
    const uint8_t *end = data_ptr + total_size;
    auto read_raw = [&](void *dest, size_t size) {
      if (cursor + size > end)
        return false;
      std::memcpy(dest, cursor, size);
      cursor += size;
      return true;
    };
    auto read_string = [&](std::string &str) {
      uint16_t len = 0;
      if (!read_raw(&len, sizeof(len)))
        return false;
      if (len > 0) {
        if (cursor + len > end)
          return false;
        str.assign(reinterpret_cast<const char *>(cursor), len);
        cursor += len;
      }
      return true;
    };

    uint32_t count = 0;
    if (!read_raw(&count, sizeof(count)))
      return false;
    if (count != emoji_db.size()) {
      g_warning("Locale %s has %u entries, expected %zu", code.c_str(), count,
                emoji_db.size());
      return false;
    }

    std::vector<LocalizedEmoji> loaded(count);
    for (uint32_t i = 0; i < count; ++i) {
      if (!read_string(loaded[i].description) ||
          !read_string(loaded[i].keywords))
        return false;
    }
    out = std::move(loaded);
    return true;
  } catch (const Glib::Error &ex) {
    g_warning("Locale Load Error (%s): %s", code.c_str(), ex.what());
    return false;
  }
}

void EmojiManager::rebuild_localized_data() {
  localized_descriptions.assign(emoji_db.size(), {});
  search_index.assign(emoji_db.size(), {});

  for (size_t i = 0; i < emoji_db.size(); ++i) {
    const LocalizedEmoji *loc =
        i < localized.size() ? &localized[i] : nullptr;
    const std::string &description =
        (loc && !loc->description.empty()) ? loc->description
                                          : emoji_db[i].description;
    const std::string &keywords =
        (loc && !loc->keywords.empty()) ? loc->keywords : emoji_db[i].keywords;

    localized_descriptions[i] = description;
    search_index[i].description = normalize_search_text(description);

    std::istringstream kw_stream(keywords);
    std::string token;
    while (std::getline(kw_stream, token, '|')) {
      token = trim_ascii(token);
      if (!token.empty())
        search_index[i].keywords.push_back(normalize_search_text(token));
    }
  }
}

std::string
EmojiManager::resolve_language(const std::string &requested_language) const {
  auto match_supported = [this](const std::string &candidate) -> std::string {
    for (const auto &language : languages) {
      if (ascii_iequals(language.code, candidate))
        return language.code;
    }
    return {};
  };
  auto fallback = [this, &match_supported]() -> std::string {
    auto english = match_supported("en");
    if (!english.empty())
      return english;
    return languages.empty() ? std::string("en") : languages.front().code;
  };

  std::string requested = trim_ascii(requested_language);
  if (!requested.empty() && requested != "system") {
    std::replace(requested.begin(), requested.end(), '-', '_');
    auto match = match_supported(requested);
    if (!match.empty())
      return match;
    auto parent = requested.substr(0, requested.find('_'));
    match = match_supported(parent);
    if (!match.empty())
      return match;
    return fallback();
  }

  const gchar *const *names = g_get_language_names();
  for (int i = 0; names && names[i]; ++i) {
    std::string candidate = names[i];
    auto cut = candidate.find_first_of(".@");
    if (cut != std::string::npos)
      candidate = candidate.substr(0, cut);
    std::replace(candidate.begin(), candidate.end(), '-', '_');

    std::string lower = candidate;
    for (char &c : lower)
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    if (lower.rfind("zh", 0) == 0) {
      if (lower.find("hant") != std::string::npos ||
          lower.find("_tw") != std::string::npos ||
          lower.find("_hk") != std::string::npos ||
          lower.find("_mo") != std::string::npos) {
        auto traditional = match_supported("zh_Hant");
        if (!traditional.empty())
          return traditional;
      } else {
        auto simplified = match_supported("zh");
        if (!simplified.empty())
          return simplified;
      }
    }

    auto match = match_supported(candidate);
    if (!match.empty())
      return match;
    auto parent = candidate.substr(0, candidate.find('_'));
    match = match_supported(parent);
    if (!match.empty())
      return match;
  }

  return fallback();
}

void EmojiManager::set_language(const std::string &requested_language) {
  std::string code = resolve_language(requested_language);
  if (code == current_language && !search_index.empty())
    return;

  std::vector<LocalizedEmoji> loaded;
  bool ok = true;
  if (code != "en")
    ok = load_locale_data(code, loaded);

  if (!ok) {
    code = "en";
    loaded.clear();
  }

  localized = std::move(loaded);
  current_language = code;
  rebuild_localized_data();
}

std::string
EmojiManager::get_localized_description(const EmojiEntry &emoji) const {
  auto it = emoji_index_by_character.find(emoji.character);
  if (it != emoji_index_by_character.end() &&
      it->second < localized_descriptions.size() &&
      !localized_descriptions[it->second].empty())
    return localized_descriptions[it->second];
  return emoji.description;
}
void EmojiManager::save_as_recent(EmojiEntry emoji) {
  for (size_t i = 0; i < recents.size(); i++) {
    if (recents[i].character == emoji.character) {
      recents.erase(recents.begin() + i);
      break;
    }
  }
  if (recents.size() > 40)
    recents.pop_back();
  recents.insert(recents.begin(), emoji);
}

void EmojiManager::save_recents() {
  auto recents_path = get_recents_path();
  std::filesystem::create_directories(recents_path.parent_path());
  std::ofstream f(recents_path, std::ios::out | std::ios::trunc);
  if (!f)
    return;
  for (auto &e : recents)
    f << e.character << "\n";
}
void EmojiManager::load_recents() {
  auto recents_path = get_recents_path();

  std::ifstream f(recents_path);
  if (!f)
    return;

  std::string line;
  while (std::getline(f, line) && recents.size() < 40) {
    if (line.empty())
      continue;
    auto it =
        std::find_if(emoji_db.begin(), emoji_db.end(),
                     [&](const EmojiEntry &e) { return e.character == line; });
    if (it != emoji_db.end())
      recents.push_back(*it);
  }
}
bool EmojiManager::is_favorite(const std::string &character) const {
  return std::any_of(favorites.begin(), favorites.end(),
                     [&](const EmojiEntry &e) {
                       return e.character == character;
                     });
}
void EmojiManager::add_favorite(const EmojiEntry &emoji) {
  if (is_favorite(emoji.character))
    return;
  favorites.insert(favorites.begin(), emoji);
}
void EmojiManager::remove_favorite(const std::string &character) {
  favorites.erase(
      std::remove_if(favorites.begin(), favorites.end(),
                     [&](const EmojiEntry &e) {
                       return e.character == character;
                     }),
      favorites.end());
}
bool EmojiManager::move_favorite(const std::string &character,
                                 const std::string &target_character) {
  auto source_it = std::find_if(
      favorites.begin(), favorites.end(),
      [&](const EmojiEntry &e) { return e.character == character; });
  auto target_it = std::find_if(
      favorites.begin(), favorites.end(),
      [&](const EmojiEntry &e) { return e.character == target_character; });

  if (source_it == favorites.end() || target_it == favorites.end() ||
      source_it == target_it)
    return false;

  size_t target_index = target_it - favorites.begin();
  EmojiEntry moved = *source_it;
  favorites.erase(source_it);
  if (target_index > favorites.size())
    target_index = favorites.size();
  favorites.insert(favorites.begin() + target_index, moved);
  return true;
}
void EmojiManager::save_favorites() {
  auto favorites_path = get_favorites_path();
  std::filesystem::create_directories(favorites_path.parent_path());
  std::ofstream f(favorites_path, std::ios::out | std::ios::trunc);
  if (!f)
    return;
  for (auto &e : favorites)
    f << e.character << "\n";
}
void EmojiManager::load_favorites() {
  auto favorites_path = get_favorites_path();

  std::ifstream f(favorites_path);
  if (!f)
    return;

  favorites.clear();
  std::string line;
  while (std::getline(f, line)) {
    if (line.empty())
      continue;
    auto it =
        std::find_if(emoji_db.begin(), emoji_db.end(),
                     [&](const EmojiEntry &e) { return e.character == line; });
    if (it != emoji_db.end() && !is_favorite(line))
      favorites.push_back(*it);
  }
}

std::pair<uint32_t, uint32_t> EmojiManager::get_group_range(EmojiGroup group) {
  uint8_t g = (uint8_t)group;

  if (group_ranges[g].second == 0) { // uncomputed sentinel
    auto start = std::lower_bound(emoji_db.begin(), emoji_db.end(), g,
                                  [](const EmojiEntry &e, uint8_t val) {
                                    return static_cast<uint8_t>(e.group) < val;
                                  });
    auto end = std::upper_bound(emoji_db.begin(), emoji_db.end(), g,
                                [](uint8_t val, const EmojiEntry &e) {
                                  return val < static_cast<uint8_t>(e.group);
                                });
    group_ranges[g] = {(uint32_t)(start - emoji_db.begin()),
                       (uint32_t)(end - emoji_db.begin())};
  }

  return group_ranges[(uint32_t)group];
}
EmojiManager::EmojiEntry
EmojiManager::get_emoji_by_character(std::string character) {
  auto it = emoji_index_by_character.find(character);
  if (it != emoji_index_by_character.end())
    return emoji_db[it->second];
  return {};
}
std::string EmojiManager::get_display_character(const EmojiEntry &emoji) {
  uint8_t preferred = SettingsManager::get_instance().get_skin_tone();
  if (preferred == 0 || emoji.variants.empty())
    return emoji.character;
  for (auto &[tone_index, seq] : emoji.variants)
    if (tone_index == preferred - 1)
      return seq;
  return emoji.character;
}

std::vector<EmojiManager::EmojiEntry>
EmojiManager::find_by_query(std::string query) {
  query = normalize_search_text(trim_ascii(query));
  if (query.empty())
    return {};

  if (search_index.size() != emoji_db.size())
    rebuild_localized_data();

  std::vector<WeightedEmoji> matched_emojis;
  matched_emojis.reserve(emoji_db.size());

  std::vector<std::string> query_words;
  std::istringstream iss(query);
  std::string word;
  while (iss >> word)
    query_words.push_back(word);

  for (size_t i = 0; i < emoji_db.size(); ++i) {
    const auto &index_entry = search_index[i];
    const std::string &desc = index_entry.description;
    const auto &kw_tokens = index_entry.keywords;

    int weight = 0;

    for (const auto &kw_tok : kw_tokens) {
      if (kw_tok == query) {
        weight += 100;
        break;
      }
    }

    if (desc == query)
      weight += 90;

    for (const auto &kw_tok : kw_tokens) {
      if (kw_tok.rfind(query, 0) == 0) {
        weight += 60;
        break;
      }
    }

    if (desc.rfind(query, 0) == 0)
      weight += 50;

    for (const auto &kw_tok : kw_tokens) {
      if (kw_tok.find(query) != std::string::npos) {
        weight += 30;
        break;
      }
    }

    if (desc.find(query) != std::string::npos)
      weight += 20;

    if (query_words.size() > 1) {
      int words_matched_in_desc = 0;
      int words_matched_in_kw = 0;

      for (const auto &qw : query_words) {
        if (desc.find(qw) != std::string::npos)
          words_matched_in_desc++;

        for (const auto &kw_tok : kw_tokens) {
          if (kw_tok.find(qw) != std::string::npos) {
            words_matched_in_kw++;
            break;
          }
        }
      }

      weight +=
          (words_matched_in_kw * 15 * words_matched_in_kw) / query_words.size();
      weight += (words_matched_in_desc * 10 * words_matched_in_desc) /
                query_words.size();
    }

    if (weight == 0)
      continue;

    matched_emojis.push_back({&emoji_db[i], weight});
  }

  std::stable_sort(matched_emojis.begin(), matched_emojis.end(),
                   [](const WeightedEmoji &a, const WeightedEmoji &b) {
                     return a.weight > b.weight;
                   });

  std::vector<EmojiEntry> final_emojis;
  final_emojis.reserve(matched_emojis.size());
  for (const auto &we : matched_emojis)
    final_emojis.push_back(*we.emoji);

  return final_emojis;
}