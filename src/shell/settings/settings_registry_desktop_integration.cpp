#include "config/config_types.h"
#include "config/schema/ranges.h"
#include "i18n/i18n.h"
#include "shell/settings/settings_registry.h"
#include "shell/settings/settings_registry_common.h"
#include "system/desktop_shell_manager.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace settings::registry {

  namespace {

    SelectSetting selectWithOptions(std::vector<SelectOption> options, std::string selected) {
      if (!selected.empty()) {
        const bool present = std::any_of(options.begin(), options.end(), [&](const SelectOption& option) {
          return option.value == selected;
        });
        if (!present) {
          options.push_back(SelectOption{.value = selected, .label = selected});
        }
      }
      SelectSetting setting{std::move(options), std::move(selected)};
      setting.allowEmptySelection = true;
      setting.clearOnEmpty = true;
      return setting;
    }

    void notifyResult(bool ok, std::string_view successKey, std::string_view failureKey) {
      DesktopShellManager::instance().notify(i18n::tr(ok ? successKey : failureKey), {});
    }

    const DisplayOutputConfig* findOutputConfig(const Config& cfg, const std::string& output) {
      const auto it = std::ranges::find(cfg.display.outputs, output, &DisplayOutputConfig::name);
      return it != cfg.display.outputs.end() ? &*it : nullptr;
    }

    std::vector<SelectOption> transformOptions() {
      using i18n::tr;
      return {
          SelectOption{"normal", tr("settings.schema.display.transform.normal")},
          SelectOption{"90", tr("settings.schema.display.transform.90")},
          SelectOption{"180", tr("settings.schema.display.transform.180")},
          SelectOption{"270", tr("settings.schema.display.transform.270")},
          SelectOption{"flipped", tr("settings.schema.display.transform.flipped")},
          SelectOption{"flipped-90", tr("settings.schema.display.transform.flipped-90")},
          SelectOption{"flipped-180", tr("settings.schema.display.transform.flipped-180")},
          SelectOption{"flipped-270", tr("settings.schema.display.transform.flipped-270")},
      };
    }

    std::vector<SelectOption> powerProfileOptions() {
      using i18n::tr;
      return {
          SelectOption{"performance", tr("settings.schema.desktop-integration.profile.performance")},
          SelectOption{"balanced", tr("settings.schema.desktop-integration.profile.balanced")},
          SelectOption{"power-saver", tr("settings.schema.desktop-integration.profile.power-saver")},
      };
    }

  } // namespace

  void addDesktopIntegrationSettings(
      std::vector<SettingEntry>& entries, const Config& cfg, const RegistryEnvironment& env
  ) {
    using i18n::tr;
    const std::string gtkDescription = env.gsettingsAvailable
        ? tr("settings.schema.desktop-integration.gtk-theme.description")
        : tr("settings.schema.desktop-integration.gtk-theme.requires-gsettings");
    entries.push_back(makeEntry(
        SettingsSection::Appearance, "system-themes",
        tr("settings.schema.desktop-integration.gtk-theme.label"), gtkDescription,
        {"desktop_integration", "gtk_theme"},
        selectWithOptions(env.gtkThemeOptions, cfg.desktopIntegration.gtkTheme), "gtk theme appearance application"
    ));
    const std::string qtDescription = env.qtThemeAvailable
        ? tr("settings.schema.desktop-integration.qt-theme.description")
        : tr("settings.schema.desktop-integration.qt-theme.requires-tool");
    entries.push_back(makeEntry(
        SettingsSection::Appearance, "system-themes",
        tr("settings.schema.desktop-integration.qt-theme.label"), qtDescription,
        {"desktop_integration", "qt_theme"},
        selectWithOptions(env.qtThemeOptions, cfg.desktopIntegration.qtTheme), "qt theme qt5ct qt6ct appearance"
    ));
    entries.push_back(makeEntry(
        SettingsSection::Appearance, "system-themes",
        tr("settings.schema.desktop-integration.icon-theme.label"),
        tr("settings.schema.desktop-integration.icon-theme.description"), {"desktop_integration", "icon_theme"},
        selectWithOptions(env.iconThemeOptions, cfg.desktopIntegration.iconTheme), "icon theme appearance application"
    ));
    entries.push_back(makeEntry(
        SettingsSection::Appearance, "system-themes",
        tr("settings.schema.desktop-integration.cursor-theme.label"),
        tr("settings.schema.desktop-integration.cursor-theme.description"), {"desktop_integration", "cursor_theme"},
        selectWithOptions(env.cursorThemeOptions, cfg.desktopIntegration.cursorTheme),
        "cursor theme pointer appearance application"
    ));
    entries.push_back(makeEntry(
        SettingsSection::Appearance, "system-themes",
        tr("settings.preview.appearance.title"), tr("settings.preview.appearance.description"), {},
        ThemePreviewSetting{
            .gtkTheme = cfg.desktopIntegration.gtkTheme,
            .qtTheme = cfg.desktopIntegration.qtTheme,
            .iconTheme = cfg.desktopIntegration.iconTheme,
            .cursorTheme = cfg.desktopIntegration.cursorTheme,
        },
        "theme preview gtk qt icons cursor"
    ));

    entries.push_back(makeEntry(
        SettingsSection::Power, "integrated-power",
        tr("settings.schema.desktop-integration.power-profile.label"),
        env.powerProfilesCtlAvailable
            ? tr("settings.schema.desktop-integration.power-profile.description")
            : tr("settings.schema.desktop-integration.power-profile.requires-tool"),
        {"desktop_integration", "power_profile"},
        selectWithOptions(powerProfileOptions(), cfg.desktopIntegration.powerProfile),
        "power profile performance balanced power saver"
    ));
    entries.push_back(makeEntry(
        SettingsSection::Power, "integrated-power",
        tr("settings.schema.desktop-integration.prevent-spindown.label"),
        env.hdparmAvailable ? tr("settings.schema.desktop-integration.prevent-spindown.description")
                            : tr("settings.schema.desktop-integration.prevent-spindown.requires-tool"),
        {"desktop_integration", "prevent_disk_spindown"},
        ToggleSetting{.checked = cfg.desktopIntegration.preventDiskSpindown},
        "hard disk drive hdparm apm spin down sleep"
    ));
    entries.push_back(makeEntry(
        SettingsSection::Power, "integrated-power",
        tr("settings.schema.desktop-integration.disk-devices.label"),
        tr("settings.schema.desktop-integration.disk-devices.description"),
        {"desktop_integration", "disk_devices"},
        ListSetting{
            .items = cfg.desktopIntegration.diskDevices,
            .suggestedOptions = env.diskDeviceOptions,
        },
        "hard disk drives devices hdparm"
    ));
  }

  void addDisplaySettings(std::vector<SettingEntry>& entries, const Config& cfg, const RegistryEnvironment& env) {
    using i18n::tr;
    for (const auto& output : env.availableOutputs) {
      const std::string name = output.value;
      const DisplayOutputConfig* current = findOutputConfig(cfg, name);
      const bool enabled = current == nullptr || current->enabled;
      const std::string mode = current != nullptr && !current->mode.empty()
          ? current->mode
          : [&] {
            const auto it = env.currentOutputModes.find(name);
            return it != env.currentOutputModes.end() ? it->second : std::string{};
          }();
      const float scale = current != nullptr ? current->scale : [&] {
        const auto it = env.currentOutputScales.find(name);
        return it != env.currentOutputScales.end() ? it->second : 1.0F;
      }();
      const std::string transform = current != nullptr && !current->transform.empty()
          ? current->transform
          : [&] {
            const auto it = env.currentOutputTransforms.find(name);
            return it != env.currentOutputTransforms.end() ? it->second : std::string{"normal"};
          }();

      auto modes = env.outputModeOptions.contains(name) ? env.outputModeOptions.at(name) : std::vector<SelectOption>{};
      if (!mode.empty()) {
        const bool present = std::any_of(modes.begin(), modes.end(), [&](const SelectOption& option) {
          return option.value == mode;
        });
        if (!present) {
          modes.insert(modes.begin(), SelectOption{.value = mode, .label = mode});
        }
      }

      entries.push_back(makeEntry(
          SettingsSection::Display, "display-" + name,
          tr("settings.schema.display.enabled.label", "output", output.label),
          tr("settings.schema.display.enabled.description"), {"display", "output", name, "enabled"},
          ToggleSetting{.checked = enabled}, "display monitor output enabled"
      ));
      entries.push_back(makeEntry(
          SettingsSection::Display, "display-" + name,
          tr("settings.schema.display.mode.label", "output", output.label),
          tr("settings.schema.display.mode.description"), {"display", "output", name, "mode"},
          selectWithOptions(modes, mode), "display monitor resolution refresh rate mode"
      ));
      entries.push_back(makeEntry(
          SettingsSection::Display, "display-" + name,
          tr("settings.schema.display.scale.label", "output", output.label),
          tr("settings.schema.display.scale.description"), {"display", "output", name, "scale"},
          sliderFor(scale, aurora::config::schema::kScaleRange, false), "display monitor scale zoom"
      ));
      entries.push_back(makeEntry(
          SettingsSection::Display, "display-" + name,
          tr("settings.schema.display.transform.label", "output", output.label),
          tr("settings.schema.display.transform.description"), {"display", "output", name, "transform"},
          selectWithOptions(transformOptions(), transform), "display monitor rotation transform"
      ));
    }
  }

  void addKeyboardSettings(std::vector<SettingEntry>& entries, const Config& cfg, const RegistryEnvironment& env) {
    using i18n::tr;
    std::vector<SelectOption> layoutOptions;
    for (const auto& name : env.keyboardLayoutNames) {
      layoutOptions.push_back(SelectOption{.value = name, .label = name});
    }
    for (const auto& option : DesktopShellManager::instance().availableXkbLayouts()) {
      if (!option.variant.empty()) {
        continue;
      }
      const bool present = std::any_of(layoutOptions.begin(), layoutOptions.end(), [&](const SelectOption& existing) {
        return existing.value == option.value;
      });
      if (!present) {
        layoutOptions.push_back(
            SelectOption{.value = option.value, .label = option.label.empty() ? option.value : option.label}
        );
      }
    }
    std::vector<std::string> layouts = cfg.shell.keyboardLayout.layouts;
    if (layouts.empty()) {
      layouts = DesktopShellManager::instance().configuredXkbLayouts();
    }

    std::string switchKey = cfg.shell.keyboardLayout.switchKey;
    if (switchKey.empty()) {
      switchKey = DesktopShellManager::instance().configuredXkbSwitchKey();
    }
    if (switchKey.empty()) {
      switchKey = "grp:alt_shift_toggle";
    }

    entries.push_back(makeEntry(
        SettingsSection::Keyboard, "layouts", tr("settings.schema.keyboard.layouts.label"),
        tr("settings.schema.keyboard.layouts.description"), {"shell", "keyboard_layout", "layouts"},
        ListSetting{.items = layouts, .suggestedOptions = layoutOptions}, "keyboard input layout languages xkb"
    ));
    entries.push_back(makeEntry(
        SettingsSection::Keyboard, "layouts", tr("settings.schema.keyboard.switch.label"),
        tr("settings.schema.keyboard.switch.description"), {"shell", "keyboard_layout", "switch_key"},
        TextSetting{
            .value = switchKey, .placeholder = tr("settings.schema.keyboard.switch.placeholder"),
            .browseFileExtensions = {}
        },
        "keyboard input layout switch shortcut xkb custom grp option"
    ));
  }

  void addNetworkSettings(std::vector<SettingEntry>& entries, const Config& cfg, const RegistryEnvironment& env) {
    using i18n::tr;
    const std::string description = env.nmcliAvailable
        ? tr("settings.schema.network.wifi.description")
        : tr("settings.schema.network.wifi.requires-tool");
    entries.push_back(makeEntry(
        SettingsSection::Network, "wifi", tr("settings.schema.network.wifi.label"), description,
        {"desktop_integration", "wifi_network"},
        SearchPickerSetting{
            .options = env.wifiNetworkOptions,
            .selectedValue = cfg.desktopIntegration.wifiNetwork,
            .placeholder = tr("settings.schema.network.wifi.placeholder"),
            .emptyText = tr("settings.schema.network.wifi.empty"),
        },
        "network wireless wifi ssid connect nmcli"
    ));
    entries.push_back(makeEntry(
        SettingsSection::Network, "wifi", tr("settings.schema.network.scan.label"),
        description, {},
        ButtonSetting{
            .label = tr("settings.schema.network.scan.button"),
            .action =
                [] {
                  const bool ok = DesktopShellManager::instance().scanWifi();
                  notifyResult(ok, "settings.schema.network.scan.success", "settings.schema.network.scan.failure");
                },
            .glyph = "radar",
        },
        "network wireless wifi scan refresh"
    ));
  }

  void addAudioSettings(std::vector<SettingEntry>& entries, const Config& cfg, const RegistryEnvironment& env) {
    using i18n::tr;
    const std::string description = env.wpctlAvailable
        ? tr("settings.schema.audio.volume.description")
        : tr("settings.schema.audio.volume.requires-tool");
    entries.push_back(makeEntry(
        SettingsSection::Audio, "output", tr("settings.schema.audio.volume.label"), description,
        {"desktop_integration", "volume"},
        sliderFor(cfg.desktopIntegration.volume, aurora::config::schema::Range<double>{0.0, 1.0, 0.01}, false),
        "audio output volume pipewire wpctl sink"
    ));
  }

} // namespace settings::registry
