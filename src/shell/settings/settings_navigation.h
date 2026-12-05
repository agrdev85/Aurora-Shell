#pragma once

#include "config/config_types.h"
#include "shell/settings/settings_registry.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace settings {

  enum class NavGroup : std::uint8_t {
    Personal,
    Panels,
    System,
    Library,
    Advanced,
  };

  struct NavItem {
    SettingsSection section = SettingsSection::Home;
    std::string_view glyph;
    std::string labelKey;
    std::string labelArgument;
    bool advanced = false;
    bool dynamic = false;
    std::string context;
    std::vector<NavItem> children;
  };

  struct NavGroupModel {
    NavGroup group = NavGroup::Personal;
    std::string_view id;
    std::string labelKey;
    bool advanced = false;
    std::vector<NavItem> items;
  };

  struct NavigationModel {
    std::vector<NavItem> pinned;
    std::vector<NavGroupModel> groups;
  };

  std::string_view navigationGroupId(NavGroup group);
  std::string navigationGroupLabelKey(NavGroup group);
  std::optional<NavGroup> navigationGroupFromId(std::string_view id);
  std::optional<NavGroup> navigationGroupForSection(SettingsSection section);

  std::vector<SettingsSection> navigationVisibleSections(const Config& cfg, const std::vector<SettingEntry>& entries);

  NavigationModel buildSettingsNavigation(const Config& cfg, const std::vector<SettingsSection>& visibleSections);

} // namespace settings
