#pragma once
#include <array>
#include <filesystem>
#include <glibmm.h>
#include <string>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;
enum class EmojiGroup : uint8_t {
  SmileysEmotion = 0,
  PeopleBody,
  Component,
  AnimalsNature,
  FoodDrink,
  TravelPlaces,
  Activities,
  Objects,
  Symbols,
  Flags,
  Unknown = 0xFF
};
class EmojiManager {
public:
  static EmojiManager &get_instance() {
    static EmojiManager instance;
    return instance;
  }

  EmojiManager(const EmojiManager &) = delete;
  EmojiManager &operator=(const EmojiManager &) = delete;

  struct EmojiEntry {
    std::string character;
    std::string description;
    EmojiGroup group = EmojiGroup::Unknown;
    std::string keywords;
    std::vector<std::pair<uint8_t, std::string>> variants;
  };
  struct WeightedEmoji {
    const EmojiManager::EmojiEntry *emoji;
    int weight;
  };
  struct LanguageInfo {
    std::string code;
    std::string label;
  };

  struct ProgressValue {
    std::string stage;
    double fraction;
  };
  bool load_binary();

  const std::vector<EmojiEntry> &get_all_emoji() { return emoji_db; }
  std::vector<EmojiEntry> find_by_query(std::string query);

  EmojiEntry get_emoji_by_character(std::string character);
  static std::string get_display_character(const EmojiEntry &emoji);
  std::pair<uint32_t, uint32_t> get_group_range(EmojiGroup group);

  const std::vector<LanguageInfo> &get_languages() const { return languages; }
  const std::string &get_language() const { return current_language; }
  void set_language(const std::string &requested_language);
  std::string get_localized_description(const EmojiEntry &emoji) const;
  std::string resolve_language(const std::string &requested_language) const;
  const std::vector<EmojiEntry> &get_recents() { return recents; }
  void save_as_recent(EmojiEntry emoji);
  void save_recents();
  void load_recents();

  const std::vector<EmojiEntry> &get_favorites() { return favorites; }
  bool is_favorite(const std::string &character) const;
  void add_favorite(const EmojiEntry &emoji);
  void remove_favorite(const std::string &character);
  bool move_favorite(const std::string &character,
                     const std::string &target_character);
  void save_favorites();
  void load_favorites();

private:
  EmojiManager();

  struct LocalizedEmoji {
    std::string description;
    std::string keywords;
  };
  struct SearchIndexEntry {
    std::string description;
    std::vector<std::string> keywords;
  };

  void load_languages();
  bool load_locale_data(const std::string &code,
                        std::vector<LocalizedEmoji> &out) const;
  void rebuild_localized_data();

  std::array<std::pair<uint32_t, uint32_t>, 10> group_ranges;
  std::vector<EmojiEntry> emoji_db;
  std::vector<EmojiEntry> recents;
  std::vector<EmojiEntry> favorites;
  std::vector<LanguageInfo> languages;
  std::vector<LocalizedEmoji> localized;
  std::vector<std::string> localized_descriptions;
  std::vector<SearchIndexEntry> search_index;
  std::unordered_map<std::string, size_t> emoji_index_by_character;
  std::string current_language;
};