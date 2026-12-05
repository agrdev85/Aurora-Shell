#include "config/config_types.h"
#include "shell/settings/settings_navigation.h"
#include "shell/settings/settings_registry.h"
#include "tests/test_check.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

  using settings::NavGroup;
  using settings::NavGroupModel;
  using settings::NavItem;
  using settings::NavigationModel;
  using settings::SettingsSection;

  std::vector<SettingsSection> allSections() {
    std::vector<SettingsSection> sections;
    for (const auto& descriptor : settings::settingsSectionDescriptors()) {
      sections.push_back(descriptor.section);
    }
    return sections;
  }

  bool hasSection(const std::vector<NavItem>& items, SettingsSection section) {
    return std::ranges::any_of(items, [section](const NavItem& item) { return item.section == section; });
  }

  const NavGroupModel* findGroup(const NavigationModel& model, NavGroup group) {
    for (const auto& candidate : model.groups) {
      if (candidate.group == group) {
        return &candidate;
      }
    }
    return nullptr;
  }

  const NavItem* findItem(const NavGroupModel& group, SettingsSection section) {
    for (const auto& item : group.items) {
      if (item.section == section) {
        return &item;
      }
    }
    return nullptr;
  }

  const NavItem* findItemByContext(const NavGroupModel& group, SettingsSection section, std::string_view context) {
    for (const auto& item : group.items) {
      if (item.section == section && item.context == context) {
        return &item;
      }
    }
    return nullptr;
  }

  void checkGroupOrderAndMembership() {
    Config cfg;
    cfg.shell.hiddenSettingsSections.clear();

    const auto model = settings::buildSettingsNavigation(cfg, allSections());

    TEST_CHECK(model.pinned.size() == 1);
    TEST_CHECK(model.pinned[0].section == SettingsSection::Home);
    TEST_CHECK(model.pinned[0].labelKey == "settings.navigation.sections.home");

    TEST_CHECK(model.groups.size() == 5);
    TEST_CHECK(model.groups[0].group == NavGroup::Personal);
    TEST_CHECK(model.groups[1].group == NavGroup::Panels);
    TEST_CHECK(model.groups[2].group == NavGroup::System);
    TEST_CHECK(model.groups[3].group == NavGroup::Library);
    TEST_CHECK(model.groups[4].group == NavGroup::Advanced);
    TEST_CHECK(model.groups[0].id == "personal");
    TEST_CHECK(model.groups[1].id == "panels");
    TEST_CHECK(model.groups[2].id == "system");
    TEST_CHECK(model.groups[3].id == "library");
    TEST_CHECK(model.groups[4].id == "advanced");
    TEST_CHECK(model.groups[0].labelKey == "settings.navigation.groups.personal");
    TEST_CHECK(model.groups[4].labelKey == "settings.navigation.groups.advanced");

    const auto& personal = model.groups[0];
    TEST_CHECK(personal.items.size() == 5);
    TEST_CHECK(personal.items[0].section == SettingsSection::Appearance);
    TEST_CHECK(personal.items[1].section == SettingsSection::Effects);
    TEST_CHECK(personal.items[2].section == SettingsSection::Desktop);
    TEST_CHECK(personal.items[3].section == SettingsSection::Wallpaper);
    TEST_CHECK(personal.items[4].section == SettingsSection::LockScreen);

    const auto& panels = model.groups[1];
    TEST_CHECK(panels.items.size() == 6);
    TEST_CHECK(panels.items[0].section == SettingsSection::Dock);
    TEST_CHECK(panels.items[1].section == SettingsSection::Panels);
    TEST_CHECK(panels.items[2].section == SettingsSection::Launcher);
    TEST_CHECK(panels.items[3].section == SettingsSection::ControlCenter);
    TEST_CHECK(panels.items[4].section == SettingsSection::Notifications);
    TEST_CHECK(panels.items[5].section == SettingsSection::Osd);

    const auto& system = model.groups[2];
    TEST_CHECK(system.items.size() == 8);
    TEST_CHECK(system.items[0].section == SettingsSection::Display);
    TEST_CHECK(system.items[1].section == SettingsSection::Keyboard);
    TEST_CHECK(system.items[2].section == SettingsSection::Network);
    TEST_CHECK(system.items[3].section == SettingsSection::Audio);
    TEST_CHECK(system.items[4].section == SettingsSection::Power);
    TEST_CHECK(system.items[5].section == SettingsSection::Security);
    TEST_CHECK(system.items[6].section == SettingsSection::System);
    TEST_CHECK(system.items[7].section == SettingsSection::Screenshot);

    const auto& library = model.groups[3];
    TEST_CHECK(library.items.size() == 2);
    TEST_CHECK(library.items[0].section == SettingsSection::Templates);
    TEST_CHECK(library.items[1].section == SettingsSection::Presets);

    const auto& advanced = model.groups[4];
    TEST_CHECK(advanced.items.size() == 9);
    TEST_CHECK(advanced.items[0].section == SettingsSection::Keybinds);
    TEST_CHECK(advanced.items[1].section == SettingsSection::Services);
    TEST_CHECK(advanced.items[2].section == SettingsSection::Location);
    TEST_CHECK(advanced.items[3].section == SettingsSection::Calendar);
    TEST_CHECK(advanced.items[4].section == SettingsSection::Hooks);
    TEST_CHECK(advanced.items[5].section == SettingsSection::Niri);
    TEST_CHECK(advanced.items[6].section == SettingsSection::Umbriel);
    TEST_CHECK(advanced.items[7].section == SettingsSection::Plugins);
    TEST_CHECK(advanced.items[8].section == SettingsSection::Shell);
  }

  void checkAdvancedFlags() {
    Config cfg;
    cfg.shell.hiddenSettingsSections.clear();

    const auto model = settings::buildSettingsNavigation(cfg, allSections());
    for (const auto& group : model.groups) {
      TEST_CHECK(group.advanced == (group.group == NavGroup::Advanced));
      for (const auto& item : group.items) {
        TEST_CHECK(item.advanced == (group.group == NavGroup::Advanced));
      }
    }

    const auto* personal = findGroup(model, NavGroup::Personal);
    TEST_CHECK(personal != nullptr);
    const auto* appearance = findItem(*personal, SettingsSection::Appearance);
    TEST_CHECK(appearance != nullptr);
    TEST_CHECK(!appearance->advanced);

    const auto* advanced = findGroup(model, NavGroup::Advanced);
    TEST_CHECK(advanced != nullptr);
    const auto* keybinds = findItem(*advanced, SettingsSection::Keybinds);
    TEST_CHECK(keybinds != nullptr);
    TEST_CHECK(keybinds->advanced);
  }

  void checkHiddenSections() {
    Config cfg;
    cfg.shell.hiddenSettingsSections = {"network", "audio", "bar"};

    BarConfig bar;
    bar.name = "main";
    cfg.bars.push_back(bar);

    auto model = settings::buildSettingsNavigation(cfg, allSections());

    const auto* system = findGroup(model, NavGroup::System);
    TEST_CHECK(system != nullptr);
    TEST_CHECK(!hasSection(system->items, SettingsSection::Network));
    TEST_CHECK(!hasSection(system->items, SettingsSection::Audio));
    TEST_CHECK(hasSection(system->items, SettingsSection::Display));

    const auto* panels = findGroup(model, NavGroup::Panels);
    TEST_CHECK(panels != nullptr);
    TEST_CHECK(!hasSection(panels->items, SettingsSection::Bar));

    cfg.shell.hiddenSettingsSections = {"home"};
    model = settings::buildSettingsNavigation(cfg, allSections());
    TEST_CHECK(model.pinned.empty());
  }

  void checkLegacyIds() {
    const std::array<std::string_view, 8> legacyIds{
        "shell", "appearance", "panels", "desktop", "niri", "network", "bar", "plugins",
    };
    for (const auto id : legacyIds) {
      const auto section = settings::settingsSectionFromId(id);
      TEST_CHECK(section.has_value());
      TEST_CHECK(settings::settingsSectionId(*section) == id);
    }

    Config cfg;
    cfg.shell.hiddenSettingsSections.clear();
    BarConfig bar;
    bar.name = "main";
    cfg.bars.push_back(bar);

    const auto model = settings::buildSettingsNavigation(cfg, allSections());
    for (const auto id : legacyIds) {
      if (id == "bar") {
        const auto* panels = findGroup(model, NavGroup::Panels);
        TEST_CHECK(panels != nullptr);
        TEST_CHECK(findItemByContext(*panels, SettingsSection::Bar, "main") != nullptr);
        continue;
      }
      const auto section = *settings::settingsSectionFromId(id);
      const bool found = std::ranges::any_of(model.groups, [section](const NavGroupModel& group) {
        return hasSection(group.items, section);
      });
      TEST_CHECK(found);
    }
  }

  void checkDynamicChildren() {
    Config cfg;
    cfg.shell.hiddenSettingsSections.clear();

    BarConfig primary;
    primary.name = "primary";
    BarMonitorOverride primaryOverride;
    primaryOverride.match = "DP-1";
    primary.monitorOverrides.push_back(primaryOverride);

    BarConfig secondary;
    secondary.name = "secondary";
    BarMonitorOverride secondaryOverride;
    secondaryOverride.match = "HDMI-A-1";
    secondary.monitorOverrides.push_back(secondaryOverride);

    cfg.bars = {primary, secondary};

    DockMonitorOverride dockOverride;
    dockOverride.tableName = "dock-edp";
    dockOverride.match = "eDP-1";
    cfg.dock.monitorOverrides.push_back(dockOverride);

    const auto model = settings::buildSettingsNavigation(cfg, allSections());
    const auto* panels = findGroup(model, NavGroup::Panels);
    TEST_CHECK(panels != nullptr);

    const auto* primaryItem = findItemByContext(*panels, SettingsSection::Bar, "primary");
    TEST_CHECK(primaryItem != nullptr);
    TEST_CHECK(primaryItem->dynamic);
    TEST_CHECK(primaryItem->labelKey == "settings.entities.bar.label");
    TEST_CHECK(primaryItem->labelArgument == "primary");
    TEST_CHECK(primaryItem->glyph == settings::sectionGlyph(SettingsSection::Bar));
    TEST_CHECK(primaryItem->children.size() == 1);
    TEST_CHECK(primaryItem->children[0].section == SettingsSection::Bar);
    TEST_CHECK(primaryItem->children[0].dynamic);
    TEST_CHECK(primaryItem->children[0].labelKey == "settings.entities.monitor-override.label");
    TEST_CHECK(primaryItem->children[0].labelArgument == "DP-1");
    TEST_CHECK(primaryItem->children[0].context == "DP-1");

    const auto* secondaryItem = findItemByContext(*panels, SettingsSection::Bar, "secondary");
    TEST_CHECK(secondaryItem != nullptr);
    TEST_CHECK(secondaryItem->children.size() == 1);
    TEST_CHECK(secondaryItem->children[0].context == "HDMI-A-1");

    const auto* dock = findItem(*panels, SettingsSection::Dock);
    TEST_CHECK(dock != nullptr);
    TEST_CHECK(dock->children.size() == 1);
    TEST_CHECK(dock->children[0].section == SettingsSection::Dock);
    TEST_CHECK(dock->children[0].dynamic);
    TEST_CHECK(dock->children[0].context == "dock-edp");
    TEST_CHECK(dock->children[0].labelArgument == "eDP-1");
  }

  void checkSidebarOrder() {
    Config cfg;
    cfg.shell.hiddenSettingsSections.clear();
    cfg.visualPack.enabled = true;
    cfg.visualPack.activePack = "test";
    cfg.visualPack.layout.settings.sidebarOrder = std::vector<std::string>{"dock", "panels"};

    auto model = settings::buildSettingsNavigation(cfg, allSections());
    const auto* panels = findGroup(model, NavGroup::Panels);
    TEST_CHECK(panels != nullptr);
    TEST_CHECK(panels->items[0].section == SettingsSection::Dock);
    TEST_CHECK(panels->items[1].section == SettingsSection::Panels);
    TEST_CHECK(panels->items[2].section == SettingsSection::Launcher);

    cfg.visualPack.layout.settings.sidebarOrder = std::vector<std::string>{"plugins", "keybinds"};
    model = settings::buildSettingsNavigation(cfg, allSections());
    const auto* advanced = findGroup(model, NavGroup::Advanced);
    TEST_CHECK(advanced != nullptr);
    TEST_CHECK(advanced->items[0].section == SettingsSection::Plugins);
    TEST_CHECK(advanced->items[1].section == SettingsSection::Keybinds);
  }

  void checkVisibleSections() {
    Config cfg;

    auto visible = settings::navigationVisibleSections(cfg, {});
    TEST_CHECK(std::ranges::contains(visible, SettingsSection::Home));
    TEST_CHECK(std::ranges::contains(visible, SettingsSection::Effects));
    TEST_CHECK(std::ranges::contains(visible, SettingsSection::Presets));
    TEST_CHECK(std::ranges::contains(visible, SettingsSection::Plugins));
    TEST_CHECK(!std::ranges::contains(visible, SettingsSection::Appearance));
    TEST_CHECK(!std::ranges::contains(visible, SettingsSection::Network));
    TEST_CHECK(!std::ranges::contains(visible, SettingsSection::Bar));

    settings::SettingEntry appearanceEntry;
    appearanceEntry.section = SettingsSection::Appearance;
    visible = settings::navigationVisibleSections(cfg, {appearanceEntry});
    TEST_CHECK(std::ranges::contains(visible, SettingsSection::Appearance));

    cfg.shell.hiddenSettingsSections.clear();
    settings::SettingEntry networkEntry;
    networkEntry.section = SettingsSection::Network;
    visible = settings::navigationVisibleSections(cfg, {networkEntry});
    TEST_CHECK(std::ranges::contains(visible, SettingsSection::Network));
  }

  void checkGroupHelpers() {
    TEST_CHECK(settings::navigationGroupFromId("personal") == NavGroup::Personal);
    TEST_CHECK(settings::navigationGroupFromId("panels") == NavGroup::Panels);
    TEST_CHECK(settings::navigationGroupFromId("system") == NavGroup::System);
    TEST_CHECK(settings::navigationGroupFromId("library") == NavGroup::Library);
    TEST_CHECK(settings::navigationGroupFromId("advanced") == NavGroup::Advanced);
    TEST_CHECK(!settings::navigationGroupFromId("missing").has_value());

    TEST_CHECK(settings::navigationGroupForSection(SettingsSection::Home) == std::nullopt);
    TEST_CHECK(settings::navigationGroupForSection(SettingsSection::Wallpaper) == NavGroup::Personal);
    TEST_CHECK(settings::navigationGroupForSection(SettingsSection::Bar) == NavGroup::Panels);
    TEST_CHECK(settings::navigationGroupForSection(SettingsSection::Screenshot) == NavGroup::System);
    TEST_CHECK(settings::navigationGroupForSection(SettingsSection::Templates) == NavGroup::Library);
    TEST_CHECK(settings::navigationGroupForSection(SettingsSection::Presets) == NavGroup::Library);
    TEST_CHECK(settings::navigationGroupForSection(SettingsSection::Niri) == NavGroup::Advanced);
  }

} // namespace

int main() {
  checkGroupOrderAndMembership();
  checkAdvancedFlags();
  checkHiddenSections();
  checkLegacyIds();
  checkDynamicChildren();
  checkSidebarOrder();
  checkVisibleSections();
  checkGroupHelpers();
  return 0;
}
