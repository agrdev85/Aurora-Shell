#include "config/config_types.h"
#include "core/input/key_chord.h"
#include "core/input/keybind_action.h"
#include "i18n/i18n.h"
#include "shell/control_center/shortcut_registry.h"
#include "shell/settings/settings_registry.h"
#include "shell/settings/settings_registry_common.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace settings::registry {

  namespace {

    std::vector<KeyChord> effectiveKeybindItems(const std::vector<KeyChord>& configured, KeybindAction action) {
      if (!configured.empty()) {
        return configured;
      }
      return defaultKeybindSet(action);
    }

    struct KeybindActionSpec {
      KeybindAction action;
      std::string_view id;
      std::string_view pathKey;
      std::vector<KeyChord> KeybindsConfig::*member;
      std::string_view keywords;
    };

    const std::vector<KeybindActionSpec>& keybindActionSpecs() {
      static const std::vector<KeybindActionSpec> specs = {
          {KeybindAction::Validate, "validate", "validate", &KeybindsConfig::validate,
           "keybind shortcut hotkey enter accept submit confirm"},
          {KeybindAction::Cancel, "cancel", "cancel", &KeybindsConfig::cancel,
           "keybind shortcut hotkey escape close dismiss"},
          {KeybindAction::Left, "left", "left", &KeybindsConfig::left, "keybind shortcut hotkey arrow move"},
          {KeybindAction::Right, "right", "right", &KeybindsConfig::right, "keybind shortcut hotkey arrow move"},
          {KeybindAction::Up, "up", "up", &KeybindsConfig::up, "keybind shortcut hotkey arrow move"},
          {KeybindAction::Down, "down", "down", &KeybindsConfig::down, "keybind shortcut hotkey arrow move"},
          {KeybindAction::TabPrevious, "tab-previous", "tab_previous", &KeybindsConfig::tabPrevious,
           "keybind shortcut hotkey shift tab focus pane"},
          {KeybindAction::TabNext, "tab-next", "tab_next", &KeybindsConfig::tabNext,
           "keybind shortcut hotkey tab focus pane"},
          {KeybindAction::CategoryPrevious, "category-previous", "category_previous", &KeybindsConfig::categoryPrevious,
           "keybind shortcut hotkey cycle tab category previous"},
          {KeybindAction::CategoryNext, "category-next", "category_next", &KeybindsConfig::categoryNext,
           "keybind shortcut hotkey cycle tab category next"},
          {KeybindAction::Copy, "copy", "copy", &KeybindsConfig::copy, "keybind shortcut hotkey copy clipboard"},
          {KeybindAction::Save, "save", "save", &KeybindsConfig::save, "keybind shortcut hotkey save file"},
          {KeybindAction::SelectAll, "select-all", "select_all", &KeybindsConfig::selectAll,
           "keybind shortcut hotkey select all screenshot region desktop"},
          {KeybindAction::Delete, "delete", "delete", &KeybindsConfig::deleteEntry,
           "keybind shortcut hotkey delete remove clear"},
      };
      return specs;
    }

    std::string keybindLabelKey(std::string_view id, std::string_view part) {
      return "settings.schema.keybinds." + std::string(id) + "." + std::string(part);
    }

    std::string chordSearchSuffix(const std::vector<KeyChord>& items) {
      std::string suffix;
      for (const auto& chord : items) {
        const std::string serialized = keyChordToString(chord);
        if (!serialized.empty()) {
          suffix += ' ';
          suffix += serialized;
        }
      }
      return suffix;
    }

  } // namespace

  void addKeybindSettings(std::vector<SettingEntry>& entries, const Config& cfg) {
    using i18n::tr;
    entries.push_back(makeEntry(
        SettingsSection::Keybinds, "keybinds", tr("settings.schema.keybinds.niri.label"),
        tr("settings.schema.keybinds.niri.description"), {"keybinds", "niri"},
        StringMapSetting{
            .entries = cfg.keybinds.niriBinds,
            .keyPlaceholder = tr("settings.schema.keybinds.niri.key-placeholder"),
            .valuePlaceholder = tr("settings.schema.keybinds.niri.command-placeholder"),
        },
        "niri compositor keybind shortcut custom spawn command"
    ));

    const auto& specs = keybindActionSpecs();
    std::vector<std::vector<KeyChord>> effectiveItems;
    effectiveItems.reserve(specs.size());
    std::vector<std::string> titles;
    titles.reserve(specs.size());
    for (const auto& spec : specs) {
      effectiveItems.push_back(effectiveKeybindItems(cfg.keybinds.*spec.member, spec.action));
      titles.push_back(tr(keybindLabelKey(spec.id, "label")));
    }

    std::unordered_map<std::string, std::string> chordOwners;
    for (std::size_t i = 0; i < specs.size(); ++i) {
      for (const auto& chord : effectiveItems[i]) {
        const std::string serialized = keyChordToString(chord);
        if (!serialized.empty()) {
          chordOwners.try_emplace(serialized, titles[i]);
        }
      }
    }

    for (std::size_t i = 0; i < specs.size(); ++i) {
      const auto& spec = specs[i];
      std::unordered_map<std::string, std::string> duplicates;
      std::unordered_map<std::string, int> ownCounts;
      for (const auto& chord : effectiveItems[i]) {
        const std::string serialized = keyChordToString(chord);
        if (serialized.empty()) {
          continue;
        }
        const int count = ++ownCounts[serialized];
        const auto ownerIt = chordOwners.find(serialized);
        if (ownerIt != chordOwners.end() && ownerIt->second != titles[i]) {
          duplicates[serialized] = ownerIt->second;
        } else if (count > 1) {
          duplicates[serialized] = titles[i];
        }
      }
      const std::string searchText = std::string(spec.keywords) + " " + std::string(spec.id)
          + chordSearchSuffix(defaultKeybindSet(spec.action)) + chordSearchSuffix(effectiveItems[i]);
      entries.push_back(makeEntry(
          SettingsSection::Keybinds, "keybinds", titles[i], tr(keybindLabelKey(spec.id, "description")),
          {"keybinds", std::string(spec.pathKey)},
          KeybindListSetting{
              .items = effectiveItems[i],
              .maxItems = 4,
              .duplicates = std::move(duplicates),
          },
          searchText
      ));
    }
  }

} // namespace settings::registry
