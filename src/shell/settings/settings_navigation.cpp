#include "shell/settings/settings_navigation.h"

#include "config/ordering.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace settings {
  namespace {

    constexpr std::array<NavGroup, 5> kGroupOrder{
        NavGroup::Personal,
        NavGroup::Panels,
        NavGroup::System,
        NavGroup::Library,
        NavGroup::Advanced,
    };

    constexpr std::array<std::string_view, 32> kDefaultSectionOrder{
        "home",
        "appearance",
        "effects",
        "desktop",
        "wallpaper",
        "lock-screen",
        "bar",
        "dock",
        "panels",
        "launcher",
        "control-center",
        "notifications",
        "osd",
        "display",
        "keyboard",
        "network",
        "audio",
        "power",
        "security",
        "system",
        "screenshot",
        "templates",
        "presets",
        "keybinds",
        "services",
        "location",
        "calendar",
        "hooks",
        "niri",
        "umbriel",
        "plugins",
        "shell",
    };

    constexpr std::size_t groupIndex(NavGroup group) { return static_cast<std::size_t>(group); }

    bool sectionHidden(const Config& cfg, SettingsSection section) {
      return std::ranges::contains(cfg.shell.hiddenSettingsSections, settingsSectionId(section));
    }

    bool containsSection(const std::vector<SettingsSection>& sections, SettingsSection section) {
      return std::ranges::contains(sections, section);
    }

    NavItem staticItem(SettingsSection section) {
      NavItem item;
      item.section = section;
      item.glyph = sectionGlyph(section);
      item.labelKey = settingsSectionLabelKey(section);
      return item;
    }

    NavItem monitorOverrideItem(SettingsSection section, std::string_view label, std::string context) {
      NavItem item;
      item.section = section;
      item.glyph = "device-desktop";
      item.labelKey = "settings.entities.monitor-override.label";
      item.labelArgument = std::string(label);
      item.dynamic = true;
      item.context = std::move(context);
      return item;
    }

  } // namespace

  std::string_view navigationGroupId(NavGroup group) {
    switch (group) {
      case NavGroup::Personal:
        return "personal";
      case NavGroup::Panels:
        return "panels";
      case NavGroup::System:
        return "system";
      case NavGroup::Library:
        return "library";
      case NavGroup::Advanced:
        return "advanced";
    }
    return "personal";
  }

  std::string navigationGroupLabelKey(NavGroup group) {
    return "settings.navigation.groups." + std::string(navigationGroupId(group));
  }

  std::optional<NavGroup> navigationGroupFromId(std::string_view id) {
    for (const auto group : kGroupOrder) {
      if (navigationGroupId(group) == id) {
        return group;
      }
    }
    return std::nullopt;
  }

  std::optional<NavGroup> navigationGroupForSection(SettingsSection section) {
    switch (section) {
      case SettingsSection::Home:
        return std::nullopt;
      case SettingsSection::Appearance:
      case SettingsSection::Effects:
      case SettingsSection::Wallpaper:
      case SettingsSection::Desktop:
      case SettingsSection::LockScreen:
        return NavGroup::Personal;
      case SettingsSection::Bar:
      case SettingsSection::Dock:
      case SettingsSection::Panels:
      case SettingsSection::Launcher:
      case SettingsSection::ControlCenter:
      case SettingsSection::Notifications:
      case SettingsSection::Osd:
        return NavGroup::Panels;
      case SettingsSection::Display:
      case SettingsSection::Keyboard:
      case SettingsSection::Network:
      case SettingsSection::Audio:
      case SettingsSection::Power:
      case SettingsSection::Security:
      case SettingsSection::System:
      case SettingsSection::Screenshot:
        return NavGroup::System;
      case SettingsSection::Templates:
      case SettingsSection::Presets:
        return NavGroup::Library;
      case SettingsSection::Shell:
      case SettingsSection::Keybinds:
      case SettingsSection::Services:
      case SettingsSection::Location:
      case SettingsSection::Calendar:
      case SettingsSection::Hooks:
      case SettingsSection::Niri:
      case SettingsSection::Umbriel:
      case SettingsSection::Plugins:
        return NavGroup::Advanced;
    }
    return std::nullopt;
  }

  std::vector<SettingsSection> navigationVisibleSections(const Config& cfg, const std::vector<SettingEntry>& entries) {
    std::vector<SettingsSection> sections;
    for (const auto& descriptor : settingsSectionDescriptors()) {
      if (!descriptor.sidebar || sectionHidden(cfg, descriptor.section)) {
        continue;
      }
      const bool present = descriptor.alwaysShow
          || std::ranges::any_of(entries, [&](const SettingEntry& entry) {
            return entry.section == descriptor.section;
          });
      if (present) {
        sections.push_back(descriptor.section);
      }
    }
    return sections;
  }

  NavigationModel buildSettingsNavigation(const Config& cfg, const std::vector<SettingsSection>& visibleSections) {
    std::vector<SettingsSection> sections;
    sections.reserve(visibleSections.size() + 2);
    for (const auto section : visibleSections) {
      if (!sectionHidden(cfg, section) && !containsSection(sections, section)) {
        sections.push_back(section);
      }
    }
    if (!sectionHidden(cfg, SettingsSection::Home) && !containsSection(sections, SettingsSection::Home)) {
      sections.push_back(SettingsSection::Home);
    }
    if (!cfg.bars.empty() && !sectionHidden(cfg, SettingsSection::Bar)
        && !containsSection(sections, SettingsSection::Bar)) {
      sections.push_back(SettingsSection::Bar);
    }

    static const std::vector<std::string> kDefaultOrder(kDefaultSectionOrder.begin(), kDefaultSectionOrder.end());
    sections = aurora::config::applyPreferredOrder(
        std::move(sections), kDefaultOrder,
        [](SettingsSection section) { return std::string(settingsSectionId(section)); }
    );
    if (const auto* pack = activeVisualPack(cfg); pack != nullptr && pack->layout.settings.sidebarOrder.has_value()
        && !pack->layout.settings.sidebarOrder->empty()) {
      sections = aurora::config::applyPreferredOrder(
          std::move(sections), *pack->layout.settings.sidebarOrder,
          [](SettingsSection section) { return std::string(settingsSectionId(section)); }
      );
    }

    NavigationModel model;
    std::array<std::vector<NavItem>, 5> groupedItems;

    for (const auto section : sections) {
      if (section == SettingsSection::Home) {
        model.pinned.push_back(staticItem(section));
        continue;
      }
      if (section == SettingsSection::Bar) {
        for (const auto& bar : cfg.bars) {
          NavItem item = staticItem(SettingsSection::Bar);
          item.labelKey = "settings.entities.bar.label";
          item.labelArgument = bar.name;
          item.dynamic = true;
          item.context = bar.name;
          for (const auto& monitorOverride : bar.monitorOverrides) {
            item.children.push_back(
                monitorOverrideItem(SettingsSection::Bar, monitorOverride.match, monitorOverride.match)
            );
          }
          groupedItems[groupIndex(NavGroup::Panels)].push_back(std::move(item));
        }
        continue;
      }

      const auto group = navigationGroupForSection(section);
      if (!group.has_value()) {
        continue;
      }
      NavItem item = staticItem(section);
      item.advanced = *group == NavGroup::Advanced;
      if (section == SettingsSection::Dock) {
        for (const auto& monitorOverride : cfg.dock.monitorOverrides) {
          item.children.push_back(
              monitorOverrideItem(SettingsSection::Dock, monitorOverride.match, monitorOverride.tableName)
          );
        }
      }
      groupedItems[groupIndex(*group)].push_back(std::move(item));
    }

    for (const auto group : kGroupOrder) {
      auto& items = groupedItems[groupIndex(group)];
      if (items.empty()) {
        continue;
      }
      NavGroupModel groupModel;
      groupModel.group = group;
      groupModel.id = navigationGroupId(group);
      groupModel.labelKey = navigationGroupLabelKey(group);
      groupModel.advanced = group == NavGroup::Advanced;
      groupModel.items = std::move(items);
      model.groups.push_back(std::move(groupModel));
    }

    return model;
  }

} // namespace settings
