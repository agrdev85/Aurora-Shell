#include "calendar/calendar_discovery_state.h"
#include "calendar/calendar_service.h"
#include "calendar/vdir_reader.h"
#include "config/atomic_file.h"
#include "config/config_service.h"
#include "config/config_types.h"
#include "config/config_validate.h"
#include "config/lockscreen_looks.h"
#include "config/preset_manager.h"
#include "config/toml.h"
#include "core/deferred_call.h"
#include "i18n/i18n.h"
#include "notification/notifications.h"
#include "notification/notification_filter.h"
#include "render/render_context.h"
#include "render/scene/input_area.h"
#include "scripting/plugin_catalog.h"
#include "scripting/plugin_recommendations.h"
#include "scripting/plugin_registry.h"
#include "shell/dialog_popup_settings.h"
#include "shell/dialogs/file_dialog.h"
#include "shell/settings/bar_widget_editor.h"
#include "shell/settings/color_spec_picker.h"
#include "shell/settings/effects_presets.h"
#include "shell/settings/plugin_store_content.h"
#include "shell/settings/settings_content.h"
#include "shell/settings/settings_content_common.h"
#include "shell/settings/settings_content_plugins.h"
#include "shell/settings/settings_control_factory.h"
#include "shell/settings/settings_registry.h"
#include "shell/settings/settings_window.h"
#include "shell/settings/template_store_content.h"
#include "shell/settings/widget_settings_registry.h"
#include "system/process.h"
#include "theme/community_templates.h"
#include "ui/builders.h"
#include "ui/controls/button.h"
#include "ui/controls/context_menu.h"
#include "ui/controls/context_menu_popup.h"
#include "ui/controls/flex.h"
#include "ui/controls/input.h"
#include "ui/popup_parent.h"
#include "util/file_utils.h"
#include "util/string_utils.h"
#include "wayland/toplevel_surface.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

  constexpr std::int32_t kActionSupportReport = 1;
  constexpr std::int32_t kActionExportConfig = 2;
  constexpr std::int32_t kActionImportPreset = 3;
  constexpr std::int32_t kActionRestoreConfig = 4;
  constexpr std::string_view kCalendarDiscoveryOwner = "calendar_discovery";

  std::string calendarCredentialError(CalendarService::CredentialOperationResult result) {
    switch (result) {
    case CalendarService::CredentialOperationResult::Unavailable:
      return i18n::tr("settings.calendar-accounts.secret-service-unavailable");
    case CalendarService::CredentialOperationResult::Cancelled:
      return i18n::tr("settings.calendar-accounts.secret-service-cancelled");
    case CalendarService::CredentialOperationResult::DeniedOrLocked:
      return i18n::tr("settings.calendar-accounts.secret-service-locked");
    case CalendarService::CredentialOperationResult::CleanupError:
      return i18n::tr("settings.calendar-accounts.secret-cleanup-error");
    case CalendarService::CredentialOperationResult::FileError:
      return i18n::tr("settings.calendar-accounts.password-file-error");
    case CalendarService::CredentialOperationResult::ConfigError:
      return i18n::tr("settings.calendar-accounts.save-error");
    case CalendarService::CredentialOperationResult::MissingCredential:
    case CalendarService::CredentialOperationResult::BackendError:
      return i18n::tr("settings.calendar-accounts.secret-service-error");
    case CalendarService::CredentialOperationResult::Success:
      return {};
    }
    return i18n::tr("settings.calendar-accounts.secret-service-error");
  }

  XdgPopupParent popupParentFor(ToplevelSurface& surface, wl_output* output, std::uint32_t serial) {
    return XdgPopupParent{
        .xdgSurface = surface.xdgSurface(),
        .wlSurface = surface.wlSurface(),
        .output = output,
        .serial = serial,
        .width = surface.width(),
        .height = surface.height(),
    };
  }

  struct PluginSourceDraft {
    PluginSourceKind kind = PluginSourceKind::Git;
    std::string name;
    std::string location;
    bool enabled = true;
    bool editing = false;
    bool nameInvalid = false;
    bool locationInvalid = false;
    std::string error;
  };

  enum class CalendarAccountProvider : std::uint8_t {
    ICloud,
    CustomCalDav,
    Google,
    IcsFileURL,
    Vdir,
  };

  struct CalendarAccountDraft {
    bool creating = true;
    CalendarAccountProvider provider = CalendarAccountProvider::ICloud;
    std::string id = "personal_icloud";
    std::string name;
    std::string username;
    std::string password;
    CalendarCredentialSource credentialSource = CalendarCredentialSource::SecretService;
    std::string passwordFile;
    std::string clientCertFile;
    std::string clientKeyFile;
    std::string serverUrl;
    std::string path;
    std::string color;
    std::vector<std::string> calendars;
    std::vector<CalendarSource> discoveredCalendars;
    bool idInvalid = false;
    bool usernameInvalid = false;
    bool passwordInvalid = false;
    bool passwordFileInvalid = false;
    bool clientCertInvalid = false;
    bool clientKeyInvalid = false;
    bool serverUrlInvalid = false;
    bool pathInvalid = false;
    bool credentialOperationInFlight = false;
  };

  bool validCalendarAccountId(std::string_view id) {
    if (id.empty()) {
      return false;
    }
    return std::ranges::all_of(id, [](char ch) {
      return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_';
    });
  }

  bool calendarAccountIdExists(const Config& cfg, std::string_view id) {
    return std::ranges::contains(cfg.calendar.accounts, id, &CalendarConfig::Account::id);
  }

  bool pluginSourceNameExists(const Config& cfg, std::string_view name) {
    return std::ranges::contains(cfg.plugins.sources, name, &PluginSourceConfig::name);
  }

  std::size_t pluginSourceKindIndex(PluginSourceKind kind) { return kind == PluginSourceKind::Path ? 1U : 0U; }

  const CalendarConfig::Account* findCalendarAccount(const Config& cfg, std::string_view id) {
    const auto it = std::ranges::find(cfg.calendar.accounts, id, &CalendarConfig::Account::id);
    return it != cfg.calendar.accounts.end() ? &*it : nullptr;
  }

  std::string_view calendarProviderKey(CalendarAccountProvider provider) {
    switch (provider) {
    case CalendarAccountProvider::ICloud:
      return "icloud";
    case CalendarAccountProvider::CustomCalDav:
      return "custom";
    case CalendarAccountProvider::Google:
      return "google";
    case CalendarAccountProvider::IcsFileURL:
      return "ics";
    case CalendarAccountProvider::Vdir:
      return "vdir";
    }
    return "icloud";
  }

  std::string calendarProviderTitle(CalendarAccountProvider provider) {
    switch (provider) {
    case CalendarAccountProvider::ICloud:
      return i18n::tr("settings.calendar-accounts.provider.icloud");
    case CalendarAccountProvider::CustomCalDav:
      return i18n::tr("settings.calendar-accounts.provider.custom");
    case CalendarAccountProvider::Google:
      return i18n::tr("settings.calendar-accounts.provider.google");
    case CalendarAccountProvider::IcsFileURL:
      return i18n::tr("settings.calendar-accounts.provider.ics");
    case CalendarAccountProvider::Vdir:
      return i18n::tr("settings.calendar-accounts.provider.vdir");
    }
    return i18n::tr("settings.calendar-accounts.provider.icloud");
  }

  bool calendarSourceChecked(const CalendarAccountDraft& draft, const CalendarSource& source) {
    return draft.calendars.empty() ? source.defaultSelected : std::ranges::contains(draft.calendars, source.id);
  }

  std::string trimInput(Input* input) { return input != nullptr ? StringUtils::trim(input->value()) : std::string{}; }

  std::string sessionActionTitle(const SessionPanelActionConfig& row) {
    return settings::sessionActionDisplayTitle(row);
  }

  std::string idleBehaviorTitle(const IdleBehaviorConfig& row) {
    IdleBehaviorConfig norm = row;
    normalizeIdleBehaviorAction(norm);
    if (norm.action == "lock") {
      return i18n::tr("settings.idle.behavior.kind.lock");
    }
    if (norm.action == "screen_off") {
      return i18n::tr("settings.idle.behavior.kind.screen-off");
    }
    if (norm.action == "suspend") {
      return i18n::tr("settings.idle.behavior.kind.suspend");
    }
    if (norm.action == "lock_and_suspend") {
      return i18n::tr("settings.idle.behavior.kind.lock-and-suspend");
    }
    if (!StringUtils::trim(row.name).empty()) {
      return row.name;
    }
    return i18n::tr("settings.idle.behavior.unnamed");
  }

  std::string notificationFilterTitle(const NotificationFilterConfig& row) {
    if (!row.match.empty()) {
      return row.match;
    }
    if (!StringUtils::trim(row.name).empty()) {
      return row.name;
    }
    return i18n::tr("settings.notifications.filter.unnamed");
  }

  void normalizeIdleBehaviorNames(std::vector<IdleBehaviorConfig>& rows) {
    std::vector<std::string> used;
    used.reserve(rows.size());
    for (auto& row : rows) {
      std::string base = StringUtils::trim(row.name);
      if (base.empty()) {
        base = "idle-behavior";
      }
      for (char& ch : base) {
        if (ch == '.' || ch == '[' || ch == ']') {
          ch = '-';
        }
      }

      std::string candidate = base;
      for (int suffix = 2; std::ranges::contains(used, candidate); ++suffix) {
        candidate = std::format("{}-{}", base, suffix);
      }
      row.name = candidate;
      used.push_back(row.name);
    }
  }

  bool isBarWidgetListPath(const std::vector<std::string>& path) {
    if (path.size() < 3 || path.front() != "bar") {
      return false;
    }
    const auto& key = path.back();
    return key == "start" || key == "center" || key == "end";
  }

  std::vector<std::string> barWidgetItemsForPath(const Config& cfg, const std::vector<std::string>& path) {
    if (!isBarWidgetListPath(path) || path.size() < 3) {
      return {};
    }

    const auto* bar = settings::findBar(cfg, path[1]);
    if (bar == nullptr) {
      return {};
    }

    const auto& lane = path.back();
    if (path.size() >= 5 && path[2] == "monitor") {
      const auto* ovr = settings::findMonitorOverride(*bar, path[3]);
      if (ovr != nullptr) {
        if (lane == "start") {
          return ovr->startWidgets.value_or(bar->startWidgets);
        }
        if (lane == "center") {
          return ovr->centerWidgets.value_or(bar->centerWidgets);
        }
        if (lane == "end") {
          return ovr->endWidgets.value_or(bar->endWidgets);
        }
      }
    }

    if (lane == "start") {
      return bar->startWidgets;
    }
    if (lane == "center") {
      return bar->centerWidgets;
    }
    if (lane == "end") {
      return bar->endWidgets;
    }
    return {};
  }

} // namespace

void SettingsWindow::openActionsMenu() {
  if (m_wayland == nullptr
      || m_renderContext == nullptr
      || m_surface == nullptr
      || m_actionsMenuButton == nullptr
      || m_surface->xdgSurface() == nullptr) {
    return;
  }

  if (m_actionsMenuPopup == nullptr) {
    m_actionsMenuPopup = std::make_unique<ContextMenuPopup>(*m_wayland, *m_renderContext);
    m_actionsMenuPopup->setOnActivate([this](const ContextMenuControlEntry& entry) {
      switch (entry.id) {
      case kActionSupportReport:
        if (m_actionsMenuPopup != nullptr) {
          m_actionsMenuPopup->close();
        }
        DeferredCall::callLater([this] { saveSupportReport(); });
        break;
      default:
        break;
      }
    });
  } else if (m_actionsMenuPopup->isOpen()) {
    m_actionsMenuPopup->close();
    return;
  }

  std::vector<ContextMenuControlEntry> entries;
  entries.push_back(
      {.id = kActionSupportReport,
       .label = i18n::tr("settings.window.support-report"),
       .enabled = true,
       .glyph = "info"}
  );

  float anchorAbsX = 0.0F;
  float anchorAbsY = 0.0F;
  Node::absolutePosition(m_actionsMenuButton, anchorAbsX, anchorAbsY);

  const float scale = uiScale();
  wl_output* output = m_wayland->lastPointerOutput();
  if (output == nullptr) {
    output = m_output;
  }

  if (m_config != nullptr) {
    m_actionsMenuPopup->setShadowConfig(m_config->config().shell.shadow);
  }
  m_actionsMenuPopup->open(
      ContextMenuPopupRequest{
          .entries = std::move(entries),
          .minMenuWidth = 220.0F * scale,
          .maxMenuWidth = Style::menuAutoMaxWidth * scale,
          .textScale = m_textScale,
          .maxVisible = 8,
          .anchor =
              PopupAnchorRect{
                  .x = static_cast<std::int32_t>(anchorAbsX),
                  .y = static_cast<std::int32_t>(anchorAbsY),
                  .width = static_cast<std::int32_t>(m_actionsMenuButton->width()),
                  .height = static_cast<std::int32_t>(m_actionsMenuButton->height()),
              },
          .parent = PopupSurfaceParent{
              .xdgSurface = m_surface->xdgSurface(),
              .output = output,
          },
      }
  );
}

void SettingsWindow::openConfigExportDialog() {
  if (m_surface == nullptr || m_config == nullptr) {
    return;
  }

  if (m_configExportDialogModal == nullptr) {
    m_configExportDialogModal = std::make_unique<settings::ConfigExportDialogModal>();
    m_configExportDialogModal->initialize(m_modalHost, [this] { dismissOpenSelectDropdown(); });
  }

  m_configExportDialogModal->open(
      settings::ConfigExportDialogRequest{
          .scale = uiScale(),
          .callback = [this](settings::ConfigExportMode mode, aurora::config::CredentialExportMode credentials) {
            saveConfigExport(mode, credentials);
          },
      }
  );
}

void SettingsWindow::openImportConfigDialog() {
  if (m_config == nullptr) {
    return;
  }

  FileDialogOptions options;
  options.mode = FileDialogMode::Open;
  options.title = i18n::tr("settings.window.import-config-title");
  options.extensions = {".toml"};

  const bool opened = FileDialog::open(std::move(options), [this](std::optional<std::filesystem::path> picked) {
    if (!picked.has_value() || m_config == nullptr) {
      return;
    }

    const auto path = *picked;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
      notify::error("Aurora", i18n::tr("settings.window.import-config-error"), path.string());
      return;
    }

    bool isPreset = false;
    try {
      const auto table = toml::parse_file(path.string());
      isPreset = table["aurora_preset"].as_table() != nullptr;
    } catch (const toml::parse_error& error) {
      notify::error("Aurora", i18n::tr("settings.window.import-config-error"), std::string(error.description()));
      return;
    }

    const auto configDir = std::filesystem::path(m_config->configDirPath());
    if (isPreset) {
      const auto stateDir = std::filesystem::path(m_config->settingsTomlPath()).parent_path();
      auto result = aurora::config::PresetManager::importPreset(configDir, path, stateDir);
      if (!result.ok) {
        notify::error("Aurora", i18n::tr("settings.window.import-config-error"), result.message);
        return;
      }
      bool changed = false;
      (void)m_config->clearOverridesForPreset(path, &changed);
      notify::info("Aurora", i18n::tr("settings.schema.system.presets.imported"), result.message);
      (void)process::runAsync({"aurora-shell", "msg", "config-reload"});
      return;
    }

    const auto diagnostics = aurora::config::validateConfigFile(path.string());
    if (diagnostics.hasErrors()) {
      notify::error(
          "Aurora", i18n::tr("settings.window.import-config-error"),
          diagnostics.entries.empty() ? path.string() : diagnostics.entries.front().describe()
      );
      return;
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
      notify::error("Aurora", i18n::tr("settings.window.import-config-error"), path.string());
      return;
    }
    const std::string content(
        (std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>()
    );

    const auto settingsPath = std::filesystem::path(m_config->settingsTomlPath());
    if (std::filesystem::is_regular_file(settingsPath, ec)) {
      std::filesystem::copy_file(
          settingsPath, settingsPath.string() + ".bak", std::filesystem::copy_options::overwrite_existing, ec
      );
    }
    if (!writeTextFileAtomic(settingsPath, content)) {
      notify::error("Aurora", i18n::tr("settings.window.import-config-error"), settingsPath.string());
      return;
    }

    notify::info("Aurora", i18n::tr("settings.window.import-config-done"), settingsPath.string());
    (void)process::runAsync({"aurora-shell", "msg", "config-reload"});
  });

  if (!opened) {
    notify::error("Aurora", i18n::tr("settings.window.import-config-error"), {});
  }
}

void SettingsWindow::openRestoreConfigDialog() {
  if (m_surface == nullptr || m_config == nullptr) {
    return;
  }

  if (m_configRestoreDialogModal == nullptr) {
    m_configRestoreDialogModal = std::make_unique<settings::ConfigRestoreDialogModal>();
    m_configRestoreDialogModal->initialize(m_modalHost, [this] { dismissOpenSelectDropdown(); });
  }

  const auto backupsDir = std::filesystem::path(m_config->configDirPath()) / "backups" / "manual";
  m_configRestoreDialogModal->open(
      settings::ConfigRestoreDialogRequest{
          .scale = uiScale(),
          .backupPath = backupsDir.string(),
          .callback =
              [this, backupsDir](settings::ConfigRestoreScope scope) {
                const auto stateDir = std::filesystem::path(m_config->settingsTomlPath()).parent_path();
                const auto restoreState =
                    scope == settings::ConfigRestoreScope::ConfigAndSettings ? stateDir : std::filesystem::path{};
                const auto configDir = std::filesystem::path(m_config->configDirPath());
                const auto preRestore = configDir / "backups" / "pre-restore";
                (void)aurora::config::PresetManager::backupConfig(configDir, preRestore, stateDir);
                auto result = aurora::config::PresetManager::restoreBackup(configDir, backupsDir, restoreState);
                if (!result.ok) {
                  (void)aurora::config::PresetManager::restoreBackup(configDir, preRestore, stateDir);
                  m_statusMessage = i18n::tr("settings.restore-config.error") + ": " + result.message;
                  m_statusIsError = true;
                  requestSceneRebuild();
                  return;
                }
                m_statusMessage = i18n::tr("settings.restore-config.done") + " (" + result.message + ")";
                m_statusIsError = false;
                requestSceneRebuild();
                (void)process::runAsync({"aurora-shell", "msg", "config-reload"});
              },
      }
  );
}

void SettingsWindow::openPresetSaveDialog() {
  if (m_config == nullptr || m_wayland == nullptr || m_renderContext == nullptr || m_surface == nullptr
      || m_surface->xdgSurface() == nullptr) {
    return;
  }

  const float scale = uiScale();
  auto draft = std::make_shared<std::string>();
  auto populate = [this, scale, draft](Flex& body) {
    body.addChild(
        ui::label({
            .text = i18n::tr("settings.presets.save-dialog.description"),
            .fontSize = Style::fontSizeBody * scale,
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
            .maxLines = 0,
        })
    );

    Input* nameInput = nullptr;
    body.addChild(
        ui::input({
            .out = &nameInput,
            .value = *draft,
            .placeholder = i18n::tr("settings.presets.save-dialog.placeholder"),
            .fontSize = Style::fontSizeBody * scale,
            .controlHeight = Style::controlHeight * scale,
            .horizontalPadding = Style::spaceSm * scale,
            .width = 320.0F * scale,
            .height = Style::controlHeight * scale,
        })
    );
    nameInput->setOnChange([this, draft, nameInput](const std::string& value) {
      *draft = value;
      nameInput->setInvalid(false);
      if (m_editorSheetModal != nullptr) {
        m_editorSheetModal->clearStatusMessage();
      }
    });

    const auto apply = [this, nameInput, draft] {
      const std::string name = StringUtils::trim(*draft);
      if (name.empty() || m_config == nullptr) {
        nameInput->setInvalid(true);
        return;
      }
      const auto configDir = std::filesystem::path(m_config->configDirPath());
      const auto settingsPath = std::filesystem::path(m_config->settingsTomlPath());
      const auto result = aurora::config::PresetManager::saveBundleFromCurrent(configDir, settingsPath, name);
      if (!result.ok) {
        if (m_editorSheetModal != nullptr) {
          m_editorSheetModal->setStatusMessage(i18n::tr("settings.presets.save-dialog.invalid"), true);
        }
        return;
      }
      if (m_editorSheetModal != nullptr) {
        m_editorSheetModal->close();
      }
      notify::info("Aurora", i18n::tr("settings.presets.save-dialog.done"), name);
      requestSceneRebuild();
      (void)process::runAsync({"aurora-shell", "msg", "config-reload"});
    };
    nameInput->setOnSubmit([apply](const std::string&) { apply(); });

    auto actions = ui::row({
        .align = FlexAlign::Center,
        .justify = FlexJustify::End,
        .gap = Style::spaceSm * scale,
    });
    actions->addChild(
        ui::button({
            .text = i18n::tr("common.actions.cancel"),
            .fontSize = Style::fontSizeBody * scale,
            .variant = ButtonVariant::Ghost,
            .minHeight = Style::controlHeight * scale,
            .paddingV = Style::spaceXs * scale,
            .paddingH = Style::spaceMd * scale,
            .styleRadius = Style::radiusMd,
            .styleRadiusScale = scale,
            .onClick =
                [this] {
                  if (m_editorSheetModal != nullptr) {
                    m_editorSheetModal->close();
                  }
                },
        })
    );
    actions->addChild(
        ui::button({
            .text = i18n::tr("settings.presets.save-dialog.action"),
            .fontSize = Style::fontSizeBody * scale,
            .variant = ButtonVariant::Primary,
            .minHeight = Style::controlHeight * scale,
            .paddingV = Style::spaceXs * scale,
            .paddingH = Style::spaceMd * scale,
            .styleRadius = Style::radiusMd,
            .styleRadiusScale = scale,
            .onClick = apply,
        })
    );
    body.addChild(std::move(actions));
  };

  openBarWidgetEditorSheet(
      i18n::tr("settings.presets.save-dialog.title"), std::move(populate)
  );
}

void SettingsWindow::openLockscreenLookSaveDialog() {
  if (m_config == nullptr || m_wayland == nullptr || m_renderContext == nullptr || m_surface == nullptr
      || m_surface->xdgSurface() == nullptr) {
    return;
  }

  const float scale = uiScale();
  auto draft = std::make_shared<std::string>();
  auto populate = [this, scale, draft](Flex& body) {
    body.addChild(
        ui::label({
            .text = i18n::tr("settings.lockscreen.looks.save-dialog.description"),
            .fontSize = Style::fontSizeBody * scale,
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
            .maxLines = 0,
        })
    );

    Input* nameInput = nullptr;
    body.addChild(
        ui::input({
            .out = &nameInput,
            .value = *draft,
            .placeholder = i18n::tr("settings.lockscreen.looks.save-dialog.placeholder"),
            .fontSize = Style::fontSizeBody * scale,
            .controlHeight = Style::controlHeight * scale,
            .horizontalPadding = Style::spaceSm * scale,
            .width = 320.0F * scale,
            .height = Style::controlHeight * scale,
        })
    );
    nameInput->setOnChange([this, draft, nameInput](const std::string& value) {
      *draft = value;
      nameInput->setInvalid(false);
      if (m_editorSheetModal != nullptr) {
        m_editorSheetModal->clearStatusMessage();
      }
    });

    const auto apply = [this, nameInput, draft] {
      const std::string name = StringUtils::trim(*draft);
      if (name.empty() || m_config == nullptr) {
        nameInput->setInvalid(true);
        return;
      }
      const auto result = aurora::config::saveLockscreenLookFromCurrent(*m_config, name);
      if (!result.ok) {
        if (m_editorSheetModal != nullptr) {
          m_editorSheetModal->setStatusMessage(
              result.message.empty() ? i18n::tr("settings.lockscreen.looks.save-dialog.invalid") : result.message,
              true
          );
        }
        return;
      }
      if (m_editorSheetModal != nullptr) {
        m_editorSheetModal->close();
      }
      if (!result.message.empty()) {
        notify::error("Aurora", i18n::tr("settings.lockscreen.looks.error"), result.message);
      } else {
        notify::info("Aurora", i18n::tr("settings.lockscreen.looks.save-dialog.done"), result.id);
      }
      requestSceneRebuild();
    };
    nameInput->setOnSubmit([apply](const std::string&) { apply(); });

    auto actions = ui::row({
        .align = FlexAlign::Center,
        .justify = FlexJustify::End,
        .gap = Style::spaceSm * scale,
    });
    actions->addChild(
        ui::button({
            .text = i18n::tr("common.actions.cancel"),
            .fontSize = Style::fontSizeBody * scale,
            .variant = ButtonVariant::Ghost,
            .minHeight = Style::controlHeight * scale,
            .paddingV = Style::spaceXs * scale,
            .paddingH = Style::spaceMd * scale,
            .styleRadius = Style::radiusMd,
            .styleRadiusScale = scale,
            .onClick =
                [this] {
                  if (m_editorSheetModal != nullptr) {
                    m_editorSheetModal->close();
                  }
                },
        })
    );
    actions->addChild(
        ui::button({
            .text = i18n::tr("settings.lockscreen.looks.save-dialog.action"),
            .fontSize = Style::fontSizeBody * scale,
            .variant = ButtonVariant::Primary,
            .minHeight = Style::controlHeight * scale,
            .paddingV = Style::spaceXs * scale,
            .paddingH = Style::spaceMd * scale,
            .styleRadius = Style::radiusMd,
            .styleRadiusScale = scale,
            .onClick = apply,
        })
    );
    body.addChild(std::move(actions));
  };

  openBarWidgetEditorSheet(
      i18n::tr("settings.lockscreen.looks.save-dialog.title"), std::move(populate)
  );
}

void SettingsWindow::openBarWidgetAddPopup(const std::vector<std::string>& lanePath) {
  if (m_wayland == nullptr
      || m_renderContext == nullptr
      || m_surface == nullptr
      || m_surface->xdgSurface() == nullptr
      || m_config == nullptr) {
    return;
  }

  if (m_searchPickerPopup != nullptr && m_searchPickerPopup->isOpen()) {
    m_searchPickerPopup->close();
  }
  if (m_editorSheetModal != nullptr && m_editorSheetModal->isOpen()) {
    m_editorSheetModal->close();
  }

  if (m_widgetAddPopup == nullptr) {
    m_widgetAddPopup = std::make_unique<settings::WidgetAddPopup>();
    m_widgetAddPopup->initialize(*m_wayland, *m_config, *m_renderContext);
    m_widgetAddPopup->setTextScale(m_textScale);
    m_widgetAddPopup->setOnSelect([this](
                                      const std::vector<std::string>& selectedLanePath, const std::string& value,
                                      const std::string& newInstanceType, const std::string& newInstanceId,
                                      const std::vector<std::pair<std::string, std::string>>& initialSettings
                                  ) {
      if (value.empty() || m_config == nullptr) {
        return;
      }

      const Config& activeConfig = m_config->config();
      auto laneItems = barWidgetItemsForPath(activeConfig, selectedLanePath);

      m_pendingDeleteWidgetName.clear();
      m_pendingDeleteWidgetSettingPath.clear();
      m_renamingWidgetName.clear();
      m_editingWidgetName.clear();

      if (!newInstanceType.empty() && !newInstanceId.empty()) {
        laneItems.push_back(newInstanceId);
        std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>> overrides = {
            {{"widget", newInstanceId, "type"}, newInstanceType},
        };
        for (const auto& [key, settingValue] : initialSettings) {
          overrides.push_back({{"widget", newInstanceId, key}, settingValue});
        }
        overrides.emplace_back(selectedLanePath, laneItems);
        setSettingOverrides(overrides);
        return;
      }

      laneItems.push_back(value);
      setSettingOverride(selectedLanePath, laneItems);
    });
  }

  wl_output* output = m_wayland->lastPointerOutput();
  if (output == nullptr) {
    output = m_output;
  }

  m_widgetAddPopup->open(
      settings::WidgetAddPopupRequest{
          .parent = popupParentFor(*m_surface, output, m_wayland->lastInputSerial()),
          .lanePath = lanePath,
          .config = m_config->config(),
          .scale = uiScale(),
      }
  );
}

void SettingsWindow::openSearchPickerPopup(settings::SearchPickerOpenRequest request) {
  if (m_wayland == nullptr
      || m_renderContext == nullptr
      || m_surface == nullptr
      || m_surface->xdgSurface() == nullptr
      || m_config == nullptr
      || request.options.empty()) {
    return;
  }

  if (m_searchPickerPopup == nullptr) {
    m_searchPickerPopup = std::make_unique<SearchPickerPopup>();
    m_searchPickerPopup->initialize(*m_wayland, dialogPopupSettings(*m_config), *m_renderContext);
    m_searchPickerPopup->setTextScale(m_textScale);
  }

  if (m_widgetAddPopup != nullptr && m_widgetAddPopup->isOpen()) {
    m_widgetAddPopup->close();
  }

  // `currentValue` follows picks so a picker that stays open skips re-applying the option already applied.
  m_searchPickerPopup->setOnSelect([this, settingPath = request.settingPath, currentValue = request.selectedValue,
                                    onSelect = request.onSelect](const std::string& value) mutable {
    if (value == currentValue) {
      return;
    }
    currentValue = value;
    if (onSelect) {
      onSelect(value);
      return;
    }
    if (value.empty()) {
      clearSettingOverride(settingPath);
      return;
    }
    setSettingOverride(settingPath, value);
  });

  std::vector<SearchPickerOption> pickerOptions;
  pickerOptions.reserve(request.options.size());
  for (const auto& opt : request.options) {
    pickerOptions.push_back(
        SearchPickerOption{
            .value = opt.value,
            .label = opt.label,
            .description = opt.description,
            .group = opt.group,
            .enabled = opt.enabled,
            .icon = opt.icon,
            .preview = opt.preview,
            .previewImage = opt.previewImage,
        }
    );
  }

  wl_output* output = m_wayland->lastPointerOutput();
  if (output == nullptr) {
    output = m_output;
  }

  XdgPopupParent parent = popupParentFor(*m_surface, output, m_wayland->lastInputSerial());

  m_searchPickerPopup->open(
      SearchPickerPopupRequest{
          .parent = parent,
          .title = std::move(request.title),
          .options = std::move(pickerOptions),
          .selectedValue = std::move(request.selectedValue),
          .placeholder = std::move(request.placeholder),
          .emptyText = std::move(request.emptyText),
          .scale = uiScale(),
          .keepOpenOnSelect = request.keepOpenOnSelect,
      }
  );
}

void SettingsWindow::openMonitorOverrideCreateDialog(std::optional<std::string> barName) {
  if (m_wayland == nullptr
      || m_renderContext == nullptr
      || m_surface == nullptr
      || m_surface->xdgSurface() == nullptr
      || m_config == nullptr) {
    return;
  }

  if (m_editorSheetModal != nullptr && m_editorSheetModal->isOpen()) {
    m_editorSheetModal->close();
  }
  if (m_widgetAddPopup != nullptr && m_widgetAddPopup->isOpen()) {
    m_widgetAddPopup->close();
  }
  if (m_searchPickerPopup != nullptr && m_searchPickerPopup->isOpen()) {
    m_searchPickerPopup->close();
  }

  const Config& cfg = m_config->config();
  const BarConfig* bar = barName ? settings::findBar(cfg, *barName) : nullptr;
  if (barName && bar == nullptr) {
    return;
  }

  if (m_editorSheetModal == nullptr) {
    m_editorSheetModal = std::make_unique<settings::SettingsSheetModal>();
    m_editorSheetModal->initialize(m_modalHost, [this] { dismissOpenSelectDropdown(); });
  }

  const float scale = uiScale();
  const std::vector<settings::SelectOption> outputs = availableOutputs();

  std::vector<std::string> existingMatches;
  if (bar != nullptr) {
    existingMatches.reserve(bar->monitorOverrides.size());
    for (const auto& monitorOverride : bar->monitorOverrides) {
      existingMatches.push_back(monitorOverride.match);
    }
  } else {
    existingMatches.reserve(cfg.dock.monitorOverrides.size());
    for (const auto& monitorOverride : cfg.dock.monitorOverrides) {
      existingMatches.push_back(monitorOverride.match);
    }
  }

  // Transient value of the pending match, shared between the segmented picker, the free-text input,
  // and the create action. Held here (not on SettingsWindow) so it lives and dies with this dialog.
  // Defaults to the first detected output so the common case (pick a connected monitor) is one click;
  // with no detected outputs it stays empty and the "Custom" free-text field takes over.
  auto matchState = std::make_shared<std::string>();
  if (!outputs.empty()) {
    *matchState = outputs.front().value;
  }

  auto populate = [this, scale, outputs, existingMatches, barName, matchState](Flex& body) {
    // Derive the selected segment and whether the free-text input is shown from the current value.
    // A detected connector match selects its segment and hides the input; anything else (an empty or
    // free-text value) selects the trailing "Custom" segment and shows the input.
    std::size_t selectedOutput = outputs.size();
    for (std::size_t i = 0; i < outputs.size(); ++i) {
      if (outputs[i].value == *matchState) {
        selectedOutput = i;
        break;
      }
    }
    const bool customSelected = outputs.empty() || selectedOutput == outputs.size();

    Input* inputPtr = nullptr;
    auto input = ui::input({
        .out = &inputPtr,
        .value = *matchState,
        .placeholder = i18n::tr("settings.entities.monitor-override.match-placeholder"),
        .fontSize = Style::fontSizeBody * scale,
        .controlHeight = Style::controlHeight * scale,
        .horizontalPadding = Style::spaceSm * scale,
        .width = 280.0F * scale,
        .height = Style::controlHeight * scale,
        .visible = customSelected ? std::nullopt : std::optional<bool>{false},
        .participatesInLayout = customSelected ? std::nullopt : std::optional<bool>{false},
    });
    inputPtr->setOnChange([this, matchState, inputPtr](const std::string& value) {
      *matchState = value;
      inputPtr->setInvalid(false);
      if (m_editorSheetModal != nullptr) {
        m_editorSheetModal->clearStatusMessage();
      }
    });

    auto doCreate = [this, existingMatches, barName, matchState, inputPtr] {
      const std::string match = StringUtils::trim(*matchState);
      if (match.empty()) {
        inputPtr->setInvalid(true);
        return;
      }
      if (std::ranges::contains(existingMatches, match)) {
        inputPtr->setInvalid(true);
        if (m_editorSheetModal != nullptr) {
          m_editorSheetModal->setStatusMessage(i18n::tr("settings.entities.monitor-override.exists"), true);
        }
        return;
      }
      if (barName) {
        createMonitorOverride(*barName, match);
      } else {
        createDockMonitorOverride(match);
      }
      if (m_editorSheetModal != nullptr) {
        m_editorSheetModal->close();
      }
    };
    inputPtr->setOnSubmit([doCreate](const std::string& /*text*/) mutable { doCreate(); });

    if (!outputs.empty()) {
      // Wrapping, fill-width pill row (same idiom as the settings group-jump pills): one pill per
      // detected output plus a trailing "Custom" pill. A fill-width wrapping row breaks onto the next
      // line for many-monitor setups; a single Segmented cannot, since it keeps every segment on one
      // line (its surface background would trail past the last segment when given room to wrap).
      Flex* pickerRow = nullptr;
      body.addChild(
          ui::row({
              .out = &pickerRow,
              .align = FlexAlign::Center,
              .wrap = true,
              .gap = Style::spaceXs * scale,
              .fillWidth = true,
          })
      );

      const auto addPill = [&](std::string text, std::string tooltip, bool selected, std::function<void()> onSelect) {
        pickerRow->addChild(
            ui::button({
                .text = std::move(text),
                .fontSize = Style::fontSizeBody * scale,
                .variant = selected ? ButtonVariant::Primary : ButtonVariant::Default,
                .tooltip = tooltip.empty() ? std::nullopt : std::optional<std::string>{std::move(tooltip)},
                .minHeight = Style::controlHeight * scale,
                .paddingV = Style::spaceXs * scale,
                .paddingH = Style::spaceMd * scale,
                .styleRadius = Style::radiusMd,
                .styleRadiusScale = scale,
                .onClick = std::move(onSelect),
            })
        );
      };

      for (std::size_t i = 0; i < outputs.size(); ++i) {
        // Connector name only on the pill (e.g. "DP-1"); the fuller "DP-1 (description)" label is the
        // tooltip and would make the pills too wide.
        addPill(
            outputs[i].value, outputs[i].label, !customSelected && i == selectedOutput,
            [this, matchState, value = outputs[i].value] {
              *matchState = value;
              if (m_editorSheetModal != nullptr) {
                m_editorSheetModal->clearStatusMessage();
                m_editorSheetModal->rebuildBody();
              }
            }
        );
      }
      // Trailing "Custom": clear the match so the free-text input takes over. Rebuild re-derives the
      // selection and the input's visibility.
      addPill(i18n::tr("settings.entities.monitor-override.custom"), {}, customSelected, [this, matchState] {
        matchState->clear();
        if (m_editorSheetModal != nullptr) {
          m_editorSheetModal->clearStatusMessage();
          m_editorSheetModal->rebuildBody();
        }
      });
    }

    body.addChild(std::move(input));
    body.addChild(
        ui::row(
            {
                .align = FlexAlign::Center,
                .justify = FlexJustify::End,
                .gap = Style::spaceSm * scale,
            },
            ui::button({
                .text = i18n::tr("common.actions.cancel"),
                .fontSize = Style::fontSizeBody * scale,
                .variant = ButtonVariant::Ghost,
                .minHeight = Style::controlHeight * scale,
                .paddingV = Style::spaceXs * scale,
                .paddingH = Style::spaceMd * scale,
                .styleRadius = Style::radiusMd,
                .styleRadiusScale = scale,
                .onClick =
                    [this] {
                      if (m_editorSheetModal != nullptr) {
                        m_editorSheetModal->close();
                      }
                    },
            }),
            ui::button({
                .text = i18n::tr("settings.entities.monitor-override.create"),
                .fontSize = Style::fontSizeBody * scale,
                .variant = ButtonVariant::Primary,
                .minHeight = Style::controlHeight * scale,
                .paddingV = Style::spaceXs * scale,
                .paddingH = Style::spaceMd * scale,
                .styleRadius = Style::radiusMd,
                .styleRadiusScale = scale,
                .onClick = doCreate,
            })
        )
    );
  };

  m_editorSheetModal->open(
      settings::SettingsSheetRequest{
          .sheetTitle = i18n::tr("settings.entities.monitor-override.new-title"),
          .populateSheetBody = std::move(populate),
          .scale = scale,
      }
  );
}

void SettingsWindow::openEffectPresetNameDialog(bool renaming) {
  if (m_wayland == nullptr || m_renderContext == nullptr || m_surface == nullptr
      || m_surface->xdgSurface() == nullptr || m_config == nullptr) {
    return;
  }
  if (m_editorSheetModal != nullptr && m_editorSheetModal->isOpen()) {
    m_editorSheetModal->close();
  }
  if (m_widgetAddPopup != nullptr && m_widgetAddPopup->isOpen()) {
    m_widgetAddPopup->close();
  }
  if (m_searchPickerPopup != nullptr && m_searchPickerPopup->isOpen()) {
    m_searchPickerPopup->close();
  }
  if (m_editorSheetModal == nullptr) {
    m_editorSheetModal = std::make_unique<settings::SettingsSheetModal>();
    m_editorSheetModal->initialize(m_modalHost, [this] { dismissOpenSelectDropdown(); });
  }

  std::vector<std::string> customNames;
  for (const auto& preset : settings::effects::loadEffectPresets(*m_config)) {
    if (!preset.builtin) {
      customNames.push_back(preset.name);
    }
  }
  if (renaming && customNames.empty()) {
    showTransientStatus(i18n::tr("settings.effects.presets.no-custom"), true);
    return;
  }

  const float scale = uiScale();
  auto draft = std::make_shared<std::string>(renaming ? customNames.front() : std::string{});
  auto populate = [this, scale, renaming, customNames, draft](Flex& body) {
    body.addChild(
        ui::label({
            .text = renaming ? i18n::tr("settings.effects.presets.rename-description")
                             : i18n::tr("settings.effects.presets.save-description"),
            .fontSize = Style::fontSizeBody * scale,
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
            .maxLines = 0,
        })
    );
    if (renaming && !customNames.empty()) {
      std::string existing;
      for (const auto& name : customNames) {
        if (!existing.empty()) {
          existing += ", ";
        }
        existing += name;
      }
      body.addChild(
          ui::label({
              .text = i18n::tr("settings.effects.presets.existing", "names", existing),
              .fontSize = Style::fontSizeCaption * scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .maxLines = 0,
          })
      );
    }

    Input* oldInputPtr = nullptr;
    if (renaming) {
      body.addChild(
          ui::input({
              .out = &oldInputPtr,
              .value = customNames.front(),
              .placeholder = i18n::tr("settings.effects.presets.current-placeholder"),
              .fontSize = Style::fontSizeBody * scale,
              .controlHeight = Style::controlHeight * scale,
              .horizontalPadding = Style::spaceSm * scale,
              .width = 320.0F * scale,
              .height = Style::controlHeight * scale,
          })
      );
    }

    Input* nameInputPtr = nullptr;
    body.addChild(
        ui::input({
            .out = &nameInputPtr,
            .value = *draft,
            .placeholder = i18n::tr("settings.effects.presets.name-placeholder"),
            .fontSize = Style::fontSizeBody * scale,
            .controlHeight = Style::controlHeight * scale,
            .horizontalPadding = Style::spaceSm * scale,
            .width = 320.0F * scale,
            .height = Style::controlHeight * scale,
        })
    );
    nameInputPtr->setOnChange([this, draft, nameInputPtr](const std::string& value) {
      *draft = value;
      nameInputPtr->setInvalid(false);
      if (m_editorSheetModal != nullptr) {
        m_editorSheetModal->clearStatusMessage();
      }
    });

    const auto apply = [this, renaming, customNames, oldInputPtr, nameInputPtr, draft] {
      const std::string oldName = oldInputPtr != nullptr ? StringUtils::trim(oldInputPtr->value()) : std::string{};
      const std::string newName = StringUtils::trim(*draft);
      if (newName.empty()) {
        nameInputPtr->setInvalid(true);
        return;
      }
      if (renaming && std::find(customNames.begin(), customNames.end(), oldName) == customNames.end()) {
        if (oldInputPtr != nullptr) {
          oldInputPtr->setInvalid(true);
        }
        return;
      }
      const bool ok = renaming
          ? settings::effects::renameEffectPreset(*m_config, oldName, newName)
          : settings::effects::saveEffectPreset(*m_config, newName, m_config->config());
      if (!ok) {
        nameInputPtr->setInvalid(true);
        if (m_editorSheetModal != nullptr) {
          m_editorSheetModal->setStatusMessage(i18n::tr("settings.effects.presets.name-error"), true);
        }
        return;
      }
      if (m_editorSheetModal != nullptr) {
        m_editorSheetModal->close();
      }
      requestSceneRebuild();
      requestRedraw();
    };
    nameInputPtr->setOnSubmit([apply](const std::string&) { apply(); });

    body.addChild(
        ui::row(
            {
                .align = FlexAlign::Center,
                .justify = FlexJustify::End,
                .gap = Style::spaceSm * scale,
            },
            ui::button({
                .text = i18n::tr("common.actions.cancel"),
                .fontSize = Style::fontSizeBody * scale,
                .variant = ButtonVariant::Ghost,
                .minHeight = Style::controlHeight * scale,
                .paddingV = Style::spaceXs * scale,
                .paddingH = Style::spaceMd * scale,
                .styleRadius = Style::radiusMd,
                .styleRadiusScale = scale,
                .onClick =
                    [this] {
                      if (m_editorSheetModal != nullptr) {
                        m_editorSheetModal->close();
                      }
                    },
            }),
            ui::button({
                .text = renaming ? i18n::tr("settings.effects.presets.rename")
                                 : i18n::tr("settings.effects.presets.save"),
                .fontSize = Style::fontSizeBody * scale,
                .variant = ButtonVariant::Primary,
                .minHeight = Style::controlHeight * scale,
                .paddingV = Style::spaceXs * scale,
                .paddingH = Style::spaceMd * scale,
                .styleRadius = Style::radiusMd,
                .styleRadiusScale = scale,
                .onClick = apply,
            })
        )
    );
  };

  m_editorSheetModal->open(settings::SettingsSheetRequest{
      .sheetTitle = renaming ? i18n::tr("settings.effects.presets.rename-title")
                             : i18n::tr("settings.effects.presets.save-title"),
      .populateSheetBody = std::move(populate),
      .scale = scale,
  });
}

void SettingsWindow::openEffectPresetDeleteDialog() {
  if (m_wayland == nullptr || m_renderContext == nullptr || m_surface == nullptr
      || m_surface->xdgSurface() == nullptr || m_config == nullptr) {
    return;
  }
  if (m_editorSheetModal != nullptr && m_editorSheetModal->isOpen()) {
    m_editorSheetModal->close();
  }
  if (m_editorSheetModal == nullptr) {
    m_editorSheetModal = std::make_unique<settings::SettingsSheetModal>();
    m_editorSheetModal->initialize(m_modalHost, [this] { dismissOpenSelectDropdown(); });
  }

  std::vector<std::string> customNames;
  for (const auto& preset : settings::effects::loadEffectPresets(*m_config)) {
    if (!preset.builtin) {
      customNames.push_back(preset.name);
    }
  }
  if (customNames.empty()) {
    showTransientStatus(i18n::tr("settings.effects.presets.no-custom"), true);
    return;
  }

  const float scale = uiScale();
  auto draft = std::make_shared<std::string>(customNames.front());
  auto populate = [this, scale, customNames, draft](Flex& body) {
    std::string existing;
    for (const auto& name : customNames) {
      if (!existing.empty()) {
        existing += ", ";
      }
      existing += name;
    }
    body.addChild(
        ui::label({
            .text = i18n::tr("settings.effects.presets.existing", "names", existing),
            .fontSize = Style::fontSizeCaption * scale,
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
            .maxLines = 0,
        })
    );
    Input* nameInputPtr = nullptr;
    body.addChild(
        ui::input({
            .out = &nameInputPtr,
            .value = *draft,
            .placeholder = i18n::tr("settings.effects.presets.current-placeholder"),
            .fontSize = Style::fontSizeBody * scale,
            .controlHeight = Style::controlHeight * scale,
            .horizontalPadding = Style::spaceSm * scale,
            .width = 320.0F * scale,
            .height = Style::controlHeight * scale,
        })
    );
    nameInputPtr->setOnChange([this, draft, nameInputPtr](const std::string& value) {
      *draft = value;
      nameInputPtr->setInvalid(false);
      if (m_editorSheetModal != nullptr) {
        m_editorSheetModal->clearStatusMessage();
      }
    });

    const auto remove = [this, customNames, nameInputPtr, draft] {
      const std::string name = StringUtils::trim(*draft);
      if (std::find(customNames.begin(), customNames.end(), name) == customNames.end()) {
        nameInputPtr->setInvalid(true);
        return;
      }
      if (!settings::effects::deleteEffectPreset(*m_config, name)) {
        nameInputPtr->setInvalid(true);
        if (m_editorSheetModal != nullptr) {
          m_editorSheetModal->setStatusMessage(i18n::tr("settings.effects.presets.delete-error"), true);
        }
        return;
      }
      if (m_editorSheetModal != nullptr) {
        m_editorSheetModal->close();
      }
      requestSceneRebuild();
      requestRedraw();
    };
    nameInputPtr->setOnSubmit([remove](const std::string&) { remove(); });

    body.addChild(
        ui::row(
            {
                .align = FlexAlign::Center,
                .justify = FlexJustify::End,
                .gap = Style::spaceSm * scale,
            },
            ui::button({
                .text = i18n::tr("common.actions.cancel"),
                .fontSize = Style::fontSizeBody * scale,
                .variant = ButtonVariant::Ghost,
                .minHeight = Style::controlHeight * scale,
                .paddingV = Style::spaceXs * scale,
                .paddingH = Style::spaceMd * scale,
                .styleRadius = Style::radiusMd,
                .styleRadiusScale = scale,
                .onClick =
                    [this] {
                      if (m_editorSheetModal != nullptr) {
                        m_editorSheetModal->close();
                      }
                    },
            }),
            ui::button({
                .text = i18n::tr("settings.effects.presets.delete"),
                .fontSize = Style::fontSizeBody * scale,
                .variant = ButtonVariant::Destructive,
                .minHeight = Style::controlHeight * scale,
                .paddingV = Style::spaceXs * scale,
                .paddingH = Style::spaceMd * scale,
                .styleRadius = Style::radiusMd,
                .styleRadiusScale = scale,
                .onClick = remove,
            })
        )
    );
  };

  m_editorSheetModal->open(settings::SettingsSheetRequest{
      .sheetTitle = i18n::tr("settings.effects.presets.delete-title"),
      .populateSheetBody = std::move(populate),
      .scale = scale,
  });
}

void SettingsWindow::resetEffectPresets() {
  DeferredCall::callLater([this] {
    if (m_config == nullptr) {
      return;
    }
    if (!settings::effects::resetEffects(*m_config)) {
      showTransientStatus(i18n::tr("settings.errors.write"), true);
      return;
    }
    requestSceneRebuild();
    requestRedraw();
  });
}

void SettingsWindow::openSessionActionEntryEditor(std::size_t index) {
  if (m_wayland == nullptr
      || m_renderContext == nullptr
      || m_surface == nullptr
      || m_surface->xdgSurface() == nullptr
      || m_config == nullptr) {
    return;
  }

  const Config& cfg = m_config->config();
  if (index >= cfg.shell.session.actions.size()) {
    return;
  }

  if (m_widgetAddPopup != nullptr && m_widgetAddPopup->isOpen()) {
    m_widgetAddPopup->close();
  }
  if (m_searchPickerPopup != nullptr && m_searchPickerPopup->isOpen()) {
    m_searchPickerPopup->close();
  }

  if (m_editorSheetModal == nullptr) {
    m_editorSheetModal = std::make_unique<settings::SettingsSheetModal>();
    m_editorSheetModal->initialize(m_modalHost, [this] { dismissOpenSelectDropdown(); });
  }
  const float scale = uiScale();
  const BarConfig* selectedBar = settings::findBar(cfg, m_selectedBarName);
  const BarMonitorOverride* selectedMonitorOverride = nullptr;
  if (selectedBar != nullptr && !m_selectedMonitorOverride.empty()) {
    selectedMonitorOverride = settings::findMonitorOverride(*selectedBar, m_selectedMonitorOverride);
  }

  auto rowState = std::make_shared<SessionPanelActionConfig>(cfg.shell.session.actions[index]);

  const auto persist = [this, rowState, index] {
    if (m_config == nullptr) {
      return;
    }
    auto next = m_config->config().shell.session.actions;
    if (index >= next.size()) {
      return;
    }
    next[index] = *rowState;
    if (m_sessionActionsEditState != nullptr && index < m_sessionActionsEditState->size()) {
      (*m_sessionActionsEditState)[index] = *rowState;
    }
    syncSessionActionInlineSummary(index, *rowState);
    setSettingOverride({"shell", "session", "actions"}, next);
    if (m_editorSheetModal != nullptr && m_editorSheetModal->isOpen()) {
      m_editorSheetModal->setSheetTitle(sessionActionTitle(*rowState));
      m_editorSheetModal->requestLayout();
    }
  };

  const auto removeRow = [this, index] {
    if (m_config == nullptr) {
      return;
    }
    auto next = m_config->config().shell.session.actions;
    if (index >= next.size()) {
      return;
    }
    next.erase(next.begin() + static_cast<std::ptrdiff_t>(index));
    setSettingOverride({"shell", "session", "actions"}, next);
    if (m_editorSheetModal != nullptr) {
      m_editorSheetModal->close();
    }
    requestContentRebuild();
  };

  auto ctx = makeContentContext(cfg, selectedBar, selectedMonitorOverride);
  ctx.openSessionActionEntryEditor = {};
  ctx.openIdleBehaviorEntryEditor = {};
  ctx.closeHostedEditor = [this] {
    if (m_editorSheetModal != nullptr) {
      m_editorSheetModal->close();
    }
  };

  const std::string sheetTitle = sessionActionTitle(*rowState);

  m_editorSheetModal->open(
      settings::SettingsSheetRequest{
          .sheetTitle = sheetTitle,
          .removeAction = removeRow,
          .populateSheetBody =
              [ctx, rowState, persist](Flex& body) mutable {
                settings::buildSessionActionEntryDetailContent(body, ctx, *rowState, persist);
              },
          .scale = scale,
      }
  );
}

void SettingsWindow::openIdleBehaviorEntryEditor(std::size_t index) {
  if (m_wayland == nullptr
      || m_renderContext == nullptr
      || m_surface == nullptr
      || m_surface->xdgSurface() == nullptr
      || m_config == nullptr) {
    return;
  }

  // Closing the previous hosted editor can commit focused fields via focus-loss callbacks.
  // Do it before reading cfg/rowState so the new editor is built from the latest config.
  if (m_editorSheetModal != nullptr && m_editorSheetModal->isOpen()) {
    m_editorSheetModal->close();
  }

  const Config& cfg = m_config->config();
  if (index >= cfg.idle.behaviors.size()) {
    return;
  }

  if (m_widgetAddPopup != nullptr && m_widgetAddPopup->isOpen()) {
    m_widgetAddPopup->close();
  }
  if (m_searchPickerPopup != nullptr && m_searchPickerPopup->isOpen()) {
    m_searchPickerPopup->close();
  }

  if (m_editorSheetModal == nullptr) {
    m_editorSheetModal = std::make_unique<settings::SettingsSheetModal>();
    m_editorSheetModal->initialize(m_modalHost, [this] { dismissOpenSelectDropdown(); });
  }
  const float scale = uiScale();
  const BarConfig* selectedBar = settings::findBar(cfg, m_selectedBarName);
  const BarMonitorOverride* selectedMonitorOverride = nullptr;
  if (selectedBar != nullptr && !m_selectedMonitorOverride.empty()) {
    selectedMonitorOverride = settings::findMonitorOverride(*selectedBar, m_selectedMonitorOverride);
  }

  auto rowState = std::make_shared<IdleBehaviorConfig>(cfg.idle.behaviors[index]);
  auto rowKey = std::make_shared<std::string>(rowState->name);
  normalizeIdleBehaviorAction(*rowState);

  const auto persist = [this, rowState, rowKey, index] {
    if (m_config == nullptr) {
      return;
    }
    normalizeIdleBehaviorAction(*rowState);
    auto next = m_config->config().idle.behaviors;
    auto target = std::ranges::find(next, *rowKey, &IdleBehaviorConfig::name);
    if (target == next.end() && index < next.size()) {
      target = next.begin() + static_cast<std::ptrdiff_t>(index);
    }
    if (target == next.end()) {
      return;
    }
    const auto targetIndex = static_cast<std::size_t>(std::distance(next.begin(), target));
    next[targetIndex] = *rowState;
    normalizeIdleBehaviorNames(next);
    *rowState = next[targetIndex];
    *rowKey = rowState->name;
    setSettingOverride({"idle", "behavior"}, next);
    requestContentRebuild();
    if (m_editorSheetModal != nullptr && m_editorSheetModal->isOpen()) {
      m_editorSheetModal->requestLayout();
    }
  };

  const auto removeRow = [this, index] {
    if (m_config == nullptr) {
      return;
    }
    auto next = m_config->config().idle.behaviors;
    if (index >= next.size()) {
      return;
    }
    next.erase(next.begin() + static_cast<std::ptrdiff_t>(index));
    normalizeIdleBehaviorNames(next);
    setSettingOverride({"idle", "behavior"}, next);
    if (m_editorSheetModal != nullptr) {
      m_editorSheetModal->close();
    }
    requestContentRebuild();
  };

  auto ctx = makeContentContext(cfg, selectedBar, selectedMonitorOverride);
  ctx.openSessionActionEntryEditor = {};
  ctx.openIdleBehaviorEntryEditor = {};
  ctx.closeHostedEditor = [this] {
    if (m_editorSheetModal != nullptr) {
      m_editorSheetModal->close();
    }
  };

  m_editorSheetModal->open(
      settings::SettingsSheetRequest{
          .sheetTitle = idleBehaviorTitle(*rowState),
          .removeAction = removeRow,
          .populateSheetBody =
              [ctx, rowState, persist](Flex& body) mutable {
                settings::buildIdleBehaviorEntryDetailContent(body, ctx, *rowState, persist);
              },
          .scale = scale,
      }
  );
}

void SettingsWindow::openIdleBehaviorCreateEditor() {
  if (m_wayland == nullptr
      || m_renderContext == nullptr
      || m_surface == nullptr
      || m_surface->xdgSurface() == nullptr
      || m_config == nullptr) {
    return;
  }

  if (m_editorSheetModal != nullptr && m_editorSheetModal->isOpen()) {
    m_editorSheetModal->close();
  }
  if (m_widgetAddPopup != nullptr && m_widgetAddPopup->isOpen()) {
    m_widgetAddPopup->close();
  }
  if (m_searchPickerPopup != nullptr && m_searchPickerPopup->isOpen()) {
    m_searchPickerPopup->close();
  }

  if (m_editorSheetModal == nullptr) {
    m_editorSheetModal = std::make_unique<settings::SettingsSheetModal>();
    m_editorSheetModal->initialize(m_modalHost, [this] { dismissOpenSelectDropdown(); });
  }

  const Config& cfg = m_config->config();
  const float scale = uiScale();
  const BarConfig* selectedBar = settings::findBar(cfg, m_selectedBarName);
  const BarMonitorOverride* selectedMonitorOverride = nullptr;
  if (selectedBar != nullptr && !m_selectedMonitorOverride.empty()) {
    selectedMonitorOverride = settings::findMonitorOverride(*selectedBar, m_selectedMonitorOverride);
  }

  auto rowState = std::make_shared<IdleBehaviorConfig>(IdleBehaviorConfig{
      .name = "idle-behavior",
      .enabled = false,
      .timeoutSeconds = 600,
      .action = "command",
      .command = "",
      .resumeCommand = "",
  });

  const auto persistDraft = [this] {
    if (m_editorSheetModal != nullptr && m_editorSheetModal->isOpen()) {
      m_editorSheetModal->requestLayout();
    }
  };

  auto ctx = makeContentContext(cfg, selectedBar, selectedMonitorOverride);
  ctx.openSessionActionEntryEditor = {};
  ctx.openIdleBehaviorEntryEditor = {};
  ctx.afterIdleBehaviorApply = [this, rowState] {
    if (m_config == nullptr) {
      return;
    }
    normalizeIdleBehaviorAction(*rowState);
    auto next = m_config->config().idle.behaviors;
    next.push_back(*rowState);
    normalizeIdleBehaviorNames(next);
    setSettingOverride({"idle", "behavior"}, next);
    requestContentRebuild();
  };
  ctx.closeHostedEditor = [this] {
    if (m_editorSheetModal != nullptr) {
      m_editorSheetModal->close();
    }
  };

  m_editorSheetModal->open(
      settings::SettingsSheetRequest{
          .sheetTitle = idleBehaviorTitle(*rowState),
          .removeAction = nullptr,
          .populateSheetBody =
              [ctx, rowState, persistDraft](Flex& body) mutable {
                settings::buildIdleBehaviorEntryDetailContent(body, ctx, *rowState, persistDraft);
              },
          .scale = scale,
      }
  );
}

void SettingsWindow::openNotificationFilterEntryEditor(std::size_t index) {
  if (m_wayland == nullptr
      || m_renderContext == nullptr
      || m_surface == nullptr
      || m_surface->xdgSurface() == nullptr
      || m_config == nullptr) {
    return;
  }

  if (m_editorSheetModal != nullptr && m_editorSheetModal->isOpen()) {
    m_editorSheetModal->close();
  }

  const Config& cfg = m_config->config();
  if (index >= cfg.notification.filters.size()) {
    return;
  }

  if (m_widgetAddPopup != nullptr && m_widgetAddPopup->isOpen()) {
    m_widgetAddPopup->close();
  }
  if (m_searchPickerPopup != nullptr && m_searchPickerPopup->isOpen()) {
    m_searchPickerPopup->close();
  }

  if (m_editorSheetModal == nullptr) {
    m_editorSheetModal = std::make_unique<settings::SettingsSheetModal>();
    m_editorSheetModal->initialize(m_modalHost, [this] { dismissOpenSelectDropdown(); });
  }
  const float scale = uiScale();
  const BarConfig* selectedBar = settings::findBar(cfg, m_selectedBarName);
  const BarMonitorOverride* selectedMonitorOverride = nullptr;
  if (selectedBar != nullptr && !m_selectedMonitorOverride.empty()) {
    selectedMonitorOverride = settings::findMonitorOverride(*selectedBar, m_selectedMonitorOverride);
  }

  auto rowState = std::make_shared<NotificationFilterConfig>(cfg.notification.filters[index]);
  auto rowKey = std::make_shared<std::string>(rowState->name);

  const auto persist = [this, rowState, rowKey, index] {
    if (m_config == nullptr) {
      return;
    }
    auto next = m_config->config().notification.filters;
    auto target = std::ranges::find(next, *rowKey, &NotificationFilterConfig::name);
    if (target == next.end() && index < next.size()) {
      target = next.begin() + static_cast<std::ptrdiff_t>(index);
    }
    if (target == next.end()) {
      return;
    }
    const auto targetIndex = static_cast<std::size_t>(std::distance(next.begin(), target));
    next[targetIndex] = *rowState;
    normalizeNotificationFilterNames(next);
    *rowState = next[targetIndex];
    *rowKey = rowState->name;
    setSettingOverride({"notification", "filter"}, next);
    requestContentRebuild();
    if (m_editorSheetModal != nullptr && m_editorSheetModal->isOpen()) {
      m_editorSheetModal->requestLayout();
    }
  };

  const auto removeRow = [this, index] {
    if (m_config == nullptr) {
      return;
    }
    auto next = m_config->config().notification.filters;
    if (index >= next.size()) {
      return;
    }
    next.erase(next.begin() + static_cast<std::ptrdiff_t>(index));
    normalizeNotificationFilterNames(next);
    setSettingOverride({"notification", "filter"}, next);
    if (m_editorSheetModal != nullptr) {
      m_editorSheetModal->close();
    }
    requestContentRebuild();
  };

  auto ctx = makeContentContext(cfg, selectedBar, selectedMonitorOverride);
  ctx.openNotificationFilterEntryEditor = {};
  ctx.afterNotificationFilterApply = [persist] { persist(); };
  ctx.closeHostedEditor = [this] {
    if (m_editorSheetModal != nullptr) {
      m_editorSheetModal->close();
    }
  };

  m_editorSheetModal->open(
      settings::SettingsSheetRequest{
          .sheetTitle = notificationFilterTitle(*rowState),
          .removeAction = removeRow,
          .populateSheetBody =
              [ctx, rowState, persist](Flex& body) mutable {
                settings::buildNotificationFilterEntryDetailContent(body, ctx, *rowState, persist);
              },
          .scale = scale,
      }
  );
}

void SettingsWindow::openNotificationFilterCreateEditor() {
  if (m_wayland == nullptr
      || m_renderContext == nullptr
      || m_surface == nullptr
      || m_surface->xdgSurface() == nullptr
      || m_config == nullptr) {
    return;
  }

  if (m_editorSheetModal != nullptr && m_editorSheetModal->isOpen()) {
    m_editorSheetModal->close();
  }
  if (m_widgetAddPopup != nullptr && m_widgetAddPopup->isOpen()) {
    m_widgetAddPopup->close();
  }
  if (m_searchPickerPopup != nullptr && m_searchPickerPopup->isOpen()) {
    m_searchPickerPopup->close();
  }

  if (m_editorSheetModal == nullptr) {
    m_editorSheetModal = std::make_unique<settings::SettingsSheetModal>();
    m_editorSheetModal->initialize(m_modalHost, [this] { dismissOpenSelectDropdown(); });
  }

  const Config& cfg = m_config->config();
  const float scale = uiScale();
  const BarConfig* selectedBar = settings::findBar(cfg, m_selectedBarName);
  const BarMonitorOverride* selectedMonitorOverride = nullptr;
  if (selectedBar != nullptr && !m_selectedMonitorOverride.empty()) {
    selectedMonitorOverride = settings::findMonitorOverride(*selectedBar, m_selectedMonitorOverride);
  }

  auto rowState = std::make_shared<NotificationFilterConfig>(NotificationFilterConfig{
      .name = "filter",
      .enabled = true,
      .match = {},
      .showToast = true,
      .saveHistory = true,
      .playSound = true,
      .bypassDnd = false,
      .allowPermanent = true,
      .allowedUrgencies = {},
  });

  const auto persistDraft = [this] {
    if (m_editorSheetModal != nullptr && m_editorSheetModal->isOpen()) {
      m_editorSheetModal->requestLayout();
    }
  };

  auto ctx = makeContentContext(cfg, selectedBar, selectedMonitorOverride);
  ctx.openNotificationFilterEntryEditor = {};
  ctx.afterNotificationFilterApply = [this, rowState] {
    if (m_config == nullptr || (rowState->match.empty() && rowState->matchContent.empty())) {
      return;
    }
    auto next = m_config->config().notification.filters;
    next.push_back(*rowState);
    normalizeNotificationFilterNames(next);
    setSettingOverride({"notification", "filter"}, next);
    requestContentRebuild();
  };
  ctx.closeHostedEditor = [this] {
    if (m_editorSheetModal != nullptr) {
      m_editorSheetModal->close();
    }
  };

  m_editorSheetModal->open(
      settings::SettingsSheetRequest{
          .sheetTitle = i18n::tr("settings.notifications.filter.add-title"),
          .removeAction = nullptr,
          .populateSheetBody =
              [ctx, rowState, persistDraft](Flex& body) mutable {
                settings::buildNotificationFilterEntryDetailContent(body, ctx, *rowState, persistDraft);
              },
          .scale = scale,
      }
  );
}

void SettingsWindow::openCalendarAccountEditor(std::optional<std::string> accountId) {
  if (m_wayland == nullptr
      || m_renderContext == nullptr
      || m_surface == nullptr
      || m_surface->xdgSurface() == nullptr
      || m_config == nullptr) {
    return;
  }

  if (m_editorSheetModal != nullptr && m_editorSheetModal->isOpen()) {
    m_editorSheetModal->close();
  }
  if (m_widgetAddPopup != nullptr && m_widgetAddPopup->isOpen()) {
    m_widgetAddPopup->close();
  }
  if (m_searchPickerPopup != nullptr && m_searchPickerPopup->isOpen()) {
    m_searchPickerPopup->close();
  }

  const Config& cfg = m_config->config();
  auto draft = std::make_shared<CalendarAccountDraft>();
  if (accountId.has_value()) {
    const CalendarConfig::Account* account = findCalendarAccount(cfg, *accountId);
    if (account == nullptr
        || (account->type != "caldav"
            && account->type != "google"
            && account->type != "ics"
            && account->type != "vdir")) {
      return;
    }
    draft->creating = false;
    draft->id = account->id;
    draft->name = account->displayName;
    draft->username = account->username;
    draft->serverUrl = account->serverUrl;
    draft->credentialSource = account->credentialSource;
    draft->passwordFile = account->passwordFile;
    draft->clientCertFile = account->clientCertFile;
    draft->clientKeyFile = account->clientKeyFile;
    draft->color = account->color;
    draft->calendars = account->calendars;
    if (account->type == "google") {
      draft->provider = CalendarAccountProvider::Google;
      const std::string rawDiscovery =
          m_config->stateString(kCalendarDiscoveryOwner, account->id + "_calendars").value_or(std::string{});
      draft->discoveredCalendars = calendar::parseCalendarSources(rawDiscovery);
    } else if (account->type == "ics") {
      draft->provider = CalendarAccountProvider::IcsFileURL;
    } else if (account->type == "vdir") {
      draft->provider = CalendarAccountProvider::Vdir;
      draft->path = account->path;
      const std::string rawDiscovery =
          m_config->stateString(kCalendarDiscoveryOwner, account->id + "_calendars").value_or(std::string{});
      draft->discoveredCalendars = calendar::parseCalendarSources(rawDiscovery);
    } else {
      draft->provider =
          account->provider == "custom" ? CalendarAccountProvider::CustomCalDav : CalendarAccountProvider::ICloud;
      const std::string rawDiscovery =
          m_config->stateString(kCalendarDiscoveryOwner, account->id + "_calendars").value_or(std::string{});
      draft->discoveredCalendars = calendar::parseCalendarSources(rawDiscovery);
    }
  }

  if (m_editorSheetModal == nullptr) {
    m_editorSheetModal = std::make_unique<settings::SettingsSheetModal>();
    m_editorSheetModal->initialize(m_modalHost, [this] { dismissOpenSelectDropdown(); });
  }

  const float scale = uiScale();
  const std::string title = draft->creating ? i18n::tr("settings.calendar-accounts.add-title")
                                            : i18n::tr("settings.calendar-accounts.edit-title");

  std::function<void()> removeAccount;
  if (!draft->creating && m_config->isOverrideOnlyCalendarAccount(draft->id)) {
    removeAccount = [this, draft, accountId = draft->id] {
      if (m_config == nullptr || m_calendarService == nullptr) {
        return;
      }
      if (draft->credentialOperationInFlight) {
        return;
      }
      draft->credentialOperationInFlight = true;
      m_calendarService->deleteAccount(
          accountId, [this, accountId] { return m_config->deleteCalendarAccountOverride(accountId); },
          [this, draft, accountId](CalendarService::CredentialOperationResult result) {
            draft->credentialOperationInFlight = false;
            if (result != CalendarService::CredentialOperationResult::Success) {
              const std::string message = result == CalendarService::CredentialOperationResult::ConfigError
                  ? i18n::tr("settings.calendar-accounts.delete-error")
                  : calendarCredentialError(result);
              markSettingsWriteError(message);
              return;
            }
            m_config->setStateString(kCalendarDiscoveryOwner, accountId + "_calendars", "");
            markSettingsWriteSuccess(true);
            if (m_editorSheetModal != nullptr) {
              m_editorSheetModal->close();
            }
          }
      );
    };
  }

  auto populateSheetBody = [this, draft, scale](Flex& body) mutable {
    if (m_config != nullptr && m_config->config().shell.offlineMode) {
      body.addChild(
          settings::makeOfflineModeNotice(scale, i18n::tr("settings.window.offline-mode-notice.calendar-account"))
      );
    }

    auto addField = [scale](Flex& parent, const std::string& label, std::unique_ptr<Node> control) {
      auto field = ui::column({
          .align = FlexAlign::Stretch,
          .gap = Style::spaceXs * scale,
      });
      field->addChild(
          ui::label({
              .text = label,
              .fontSize = Style::fontSizeCaption * scale,
              .fontWeight = FontWeight::Medium,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          })
      );
      field->addChild(std::move(control));
      parent.addChild(std::move(field));
    };

    const auto providerIndex = [](CalendarAccountProvider provider) -> std::size_t {
      switch (provider) {
      case CalendarAccountProvider::ICloud:
        return 0;
      case CalendarAccountProvider::CustomCalDav:
        return 1;
      case CalendarAccountProvider::Google:
        return 2;
      case CalendarAccountProvider::IcsFileURL:
        return 3;
      case CalendarAccountProvider::Vdir:
        return 4;
      }
      return 0;
    };
    addField(
        body, i18n::tr("settings.calendar-accounts.provider-label"),
        ui::segmented({
            .options =
                std::vector<ui::SegmentedOption>{
                    {.label = calendarProviderTitle(CalendarAccountProvider::ICloud), .glyph = "brand-apple"},
                    {.label = calendarProviderTitle(CalendarAccountProvider::CustomCalDav), .glyph = "calendar-cog"},
                    {.label = calendarProviderTitle(CalendarAccountProvider::Google), .glyph = "brand-google"},
                    {.label = calendarProviderTitle(CalendarAccountProvider::IcsFileURL), .glyph = "link"},
                    {.label = calendarProviderTitle(CalendarAccountProvider::Vdir), .glyph = "folder"}
                },
            .selectedIndex = providerIndex(draft->provider),
            .scale = scale,
            .enabled = draft->creating,
            .equalSegmentWidths = true,
            .onChange = [this, draft](std::size_t index) {
              CalendarAccountProvider provider = CalendarAccountProvider::ICloud;
              if (index == 1) {
                provider = CalendarAccountProvider::CustomCalDav;
              } else if (index == 2) {
                provider = CalendarAccountProvider::Google;
              } else if (index == 3) {
                provider = CalendarAccountProvider::IcsFileURL;
              } else if (index == 4) {
                provider = CalendarAccountProvider::Vdir;
              }

              draft->provider = provider;
              if (provider == CalendarAccountProvider::Google || provider == CalendarAccountProvider::Vdir) {
                draft->credentialSource = CalendarCredentialSource::SecretService;
                draft->passwordFile.clear();
              }
              if (provider != CalendarAccountProvider::CustomCalDav) {
                draft->clientCertFile.clear();
                draft->clientKeyFile.clear();
                draft->clientCertInvalid = false;
                draft->clientKeyInvalid = false;
              }
              bool isDefaultId = draft->id.empty()
                  || draft->id == "personal_icloud"
                  || draft->id == "home_nextcloud"
                  || draft->id == "personal_google"
                  || draft->id == "subscription"
                  || draft->id == "local_calendar";
              if (provider == CalendarAccountProvider::Google && isDefaultId) {
                draft->id = "personal_google";
              } else if (provider == CalendarAccountProvider::CustomCalDav && isDefaultId) {
                draft->id = "home_nextcloud";
              } else if (provider == CalendarAccountProvider::ICloud && isDefaultId) {
                draft->id = "personal_icloud";
              } else if (provider == CalendarAccountProvider::IcsFileURL && isDefaultId) {
                draft->id = "subscription";
              } else if (provider == CalendarAccountProvider::Vdir && isDefaultId) {
                draft->id = "local_calendar";
              }
              if (m_editorSheetModal != nullptr) {
                m_editorSheetModal->rebuildBody();
              }
            },
        })
    );

    Input* idInput = nullptr;
    addField(
        body, i18n::tr("settings.calendar-accounts.id-label"),
        ui::input({
            .out = &idInput,
            .value = draft->id,
            .placeholder = "personal_icloud",
            .invalid = draft->idInvalid,
            .enabled = draft->creating,
            .onChange = [draft](const std::string& value) {
              if (draft->creating) {
                draft->id = value;
              }
              draft->idInvalid = false;
            },
        })
    );

    Input* nameInput = nullptr;
    addField(
        body, i18n::tr("settings.calendar-accounts.name-label"),
        ui::input({
            .out = &nameInput,
            .value = draft->name,
            .placeholder = i18n::tr("settings.calendar-accounts.name-placeholder"),
            .onChange = [draft](const std::string& value) { draft->name = value; },
        })
    );

    Input* usernameInput = nullptr;
    Input* passwordInput = nullptr;
    Input* passwordFileInput = nullptr;
    Input* clientCertInput = nullptr;
    Input* clientKeyInput = nullptr;
    Input* serverInput = nullptr;
    Input* pathInput = nullptr;
    if (draft->provider != CalendarAccountProvider::Google
        && draft->provider != CalendarAccountProvider::IcsFileURL
        && draft->provider != CalendarAccountProvider::Vdir) {
      addField(
          body, i18n::tr("settings.calendar-accounts.credential-source-label"),
          ui::segmented({
              .options =
                  std::vector<ui::SegmentedOption>{
                      {.label = i18n::tr("settings.calendar-accounts.credential-source-keyring"), .glyph = "key"},
                      {.label = i18n::tr("settings.calendar-accounts.credential-source-file"), .glyph = "file-text"},
                  },
              .selectedIndex = draft->credentialSource == CalendarCredentialSource::File ? 1U : 0U,
              .scale = scale,
              .enabled = draft->creating,
              .equalSegmentWidths = true,
              .onChange = [this, draft](std::size_t index) {
                draft->credentialSource =
                    index == 1 ? CalendarCredentialSource::File : CalendarCredentialSource::SecretService;
                draft->password.clear();
                draft->passwordFile.clear();
                draft->passwordInvalid = false;
                draft->passwordFileInvalid = false;
                if (m_editorSheetModal != nullptr) {
                  m_editorSheetModal->rebuildBody();
                }
              },
          })
      );
      addField(
          body, i18n::tr("settings.calendar-accounts.username-label"),
          ui::input({
              .out = &usernameInput,
              .value = draft->username,
              .placeholder = i18n::tr("settings.calendar-accounts.username-placeholder"),
              .invalid = draft->usernameInvalid,
              .onChange = [draft](const std::string& value) {
                draft->username = value;
                draft->usernameInvalid = false;
              },
          })
      );
      if (draft->credentialSource == CalendarCredentialSource::SecretService) {
        addField(
            body, i18n::tr("settings.calendar-accounts.password-label"),
            ui::input({
                .out = &passwordInput,
                .value = {},
                .placeholder = draft->creating ? i18n::tr("settings.calendar-accounts.password-placeholder")
                                               : i18n::tr("settings.calendar-accounts.password-keep-placeholder"),
                .passwordMode = true,
                .invalid = draft->passwordInvalid,
                .onChange = [draft](const std::string& value) {
                  draft->password = value;
                  draft->passwordInvalid = false;
                },
            })
        );
      } else {
        addField(
            body, i18n::tr("settings.calendar-accounts.password-file-label"),
            ui::input({
                .out = &passwordFileInput,
                .value = draft->passwordFile,
                .placeholder = "/run/agenix/aurora-caldav",
                .invalid = draft->passwordFileInvalid,
                .enabled = draft->creating,
                .onChange = [draft](const std::string& value) {
                  draft->passwordFile = value;
                  draft->passwordFileInvalid = false;
                },
            })
        );
      }
    }
    if (draft->provider == CalendarAccountProvider::CustomCalDav) {
      addField(
          body, i18n::tr("settings.calendar-accounts.server-url-label"),
          ui::input({
              .out = &serverInput,
              .value = draft->serverUrl,
              .placeholder = "https://cloud.example.com/remote.php/dav/",
              .invalid = draft->serverUrlInvalid,
              .onChange = [draft](const std::string& value) {
                draft->serverUrl = value;
                draft->serverUrlInvalid = false;
              },
          })
      );
      addField(
          body, i18n::tr("settings.calendar-accounts.client-cert-label"),
          ui::input({
              .out = &clientCertInput,
              .value = draft->clientCertFile,
              .placeholder = "/path/to/client.pem",
              .invalid = draft->clientCertInvalid,
              .onChange = [draft](const std::string& value) {
                draft->clientCertFile = value;
                draft->clientCertInvalid = false;
              },
          })
      );
      addField(
          body, i18n::tr("settings.calendar-accounts.client-key-label"),
          ui::input({
              .out = &clientKeyInput,
              .value = draft->clientKeyFile,
              .placeholder = "/path/to/client.key",
              .invalid = draft->clientKeyInvalid,
              .onChange = [draft](const std::string& value) {
                draft->clientKeyFile = value;
                draft->clientKeyInvalid = false;
              },
          })
      );
    }
    if (draft->provider == CalendarAccountProvider::IcsFileURL) {
      addField(
          body, i18n::tr("settings.calendar-accounts.ics-url-label"),
          ui::input({
              .out = &serverInput,
              .value = draft->serverUrl,
              .placeholder = "https://example.com/calendar.ics",
              .invalid = draft->serverUrlInvalid,
              .onChange = [draft](const std::string& value) {
                draft->serverUrl = value;
                draft->serverUrlInvalid = false;
              },
          })
      );
    }
    if (draft->provider == CalendarAccountProvider::Vdir) {
      addField(
          body, i18n::tr("settings.calendar-accounts.vdir-path-label"),
          ui::input({
              .out = &pathInput,
              .value = draft->path,
              .placeholder = "~/.local/share/calendars",
              .invalid = draft->pathInvalid,
              .onChange = [draft](const std::string& value) {
                draft->path = value;
                draft->pathInvalid = false;
              },
          })
      );
    }

    addField(
        body, i18n::tr("settings.calendar-accounts.color-label"),
        settings::makeColorSpecSelect(
            settings::ColorSpecSelectOptions{
                .roles = {},
                .selectedValue = draft->color,
                .allowNone = true,
                .allowCustomColor = true,
                .noneLabel = {},
                .fontSize = Style::fontSizeBody * scale,
                .controlHeight = Style::controlHeight * scale,
                .glyphSize = Style::fontSizeBody * scale,
                .flexGrow = true,
            },
            [draft](const std::string& value) { draft->color = StringUtils::trim(value); },
            [draft] { draft->color.clear(); }
        )
    );

    if (!draft->creating && !draft->discoveredCalendars.empty()) {
      auto calendars = ui::column({
          .align = FlexAlign::Stretch,
          .gap = Style::spaceXs * scale,
      });
      calendars->addChild(
          ui::label({
              .text = i18n::tr("settings.calendar-accounts.calendars-label"),
              .fontSize = Style::fontSizeCaption * scale,
              .fontWeight = FontWeight::Medium,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          })
      );

      auto list = ui::column({
          .align = FlexAlign::Stretch,
          .gap = Style::spaceXs * scale,
          .padding = Style::spaceSm * scale,
          .fill = colorSpecFromRole(ColorRole::SurfaceContainerLow),
          .styleRadius = Style::radiusMd,
          .styleRadiusScale = scale,
      });
      for (const CalendarSource& source : draft->discoveredCalendars) {
        const bool checked = calendarSourceChecked(*draft, source);
        auto row = ui::row({
            .align = FlexAlign::Center,
            .gap = Style::spaceSm * scale,
            .fillWidth = true,
        });
        auto info = ui::column({
            .align = FlexAlign::Start,
            .gap = 2.0F * scale,
            .flexGrow = 1.0F,
        });
        info->addChild(
            ui::label({
                .text = source.name.empty() ? source.id : source.name,
                .fontSize = Style::fontSizeBody * scale,
                .fontWeight = FontWeight::Medium,
                .color = colorSpecFromRole(ColorRole::OnSurface),
                .maxLines = 1,
                .ellipsize = TextEllipsize::End,
            })
        );
        if (!source.name.empty()) {
          info->addChild(
              ui::label({
                  .text = source.id,
                  .fontSize = Style::fontSizeCaption * scale,
                  .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                  .maxLines = 1,
                  .ellipsize = TextEllipsize::End,
              })
          );
        }
        row->addChild(std::move(info));
        row->addChild(
            ui::toggle({
                .checked = checked,
                .scale = scale,
                .onChange = [this, draft, sourceId = source.id](bool on) {
                  draft->calendars =
                      calendar::setCalendarSourceChecked(draft->discoveredCalendars, draft->calendars, sourceId, on);
                  if (m_editorSheetModal != nullptr) {
                    m_editorSheetModal->rebuildBody();
                  }
                },
            })
        );
        list->addChild(std::move(row));
      }
      calendars->addChild(std::move(list));
      body.addChild(std::move(calendars));
    }

    const auto persistAccount = [this, draft, idInput, nameInput, usernameInput, passwordInput, passwordFileInput,
                                 clientCertInput, clientKeyInput, serverInput,
                                 pathInput](bool closeAfter, bool connectAfter) {
      if (m_config == nullptr) {
        return;
      }
      if (draft->credentialOperationInFlight) {
        return;
      }

      draft->id = draft->creating ? trimInput(idInput) : draft->id;
      draft->name = trimInput(nameInput);
      draft->color = StringUtils::trim(draft->color);
      draft->username = trimInput(usernameInput);
      draft->password = trimInput(passwordInput);
      if (passwordFileInput != nullptr) {
        draft->passwordFile = trimInput(passwordFileInput);
      }
      if (clientCertInput != nullptr) {
        draft->clientCertFile = trimInput(clientCertInput);
      }
      if (clientKeyInput != nullptr) {
        draft->clientKeyFile = trimInput(clientKeyInput);
      }
      draft->serverUrl = trimInput(serverInput);
      if (pathInput != nullptr) {
        draft->path = trimInput(pathInput);
      }

      draft->idInvalid = false;
      draft->usernameInvalid = false;
      draft->passwordInvalid = false;
      draft->passwordFileInvalid = false;
      draft->clientCertInvalid = false;
      draft->clientKeyInvalid = false;
      draft->serverUrlInvalid = false;
      draft->pathInvalid = false;

      if (!validCalendarAccountId(draft->id)) {
        draft->idInvalid = true;
      }
      if (draft->creating && calendarAccountIdExists(m_config->config(), draft->id)) {
        draft->idInvalid = true;
      }

      const bool caldav = draft->provider == CalendarAccountProvider::ICloud
          || draft->provider == CalendarAccountProvider::CustomCalDav;
      const bool ics = draft->provider == CalendarAccountProvider::IcsFileURL;
      const bool vdir = draft->provider == CalendarAccountProvider::Vdir;
      if (caldav && draft->username.empty()) {
        draft->usernameInvalid = true;
      }
      if ((draft->provider == CalendarAccountProvider::CustomCalDav || ics) && draft->serverUrl.empty()) {
        draft->serverUrlInvalid = true;
      }
      if (caldav
          && draft->credentialSource == CalendarCredentialSource::File
          && (draft->passwordFile.empty() || !std::filesystem::path(draft->passwordFile).is_absolute())) {
        draft->passwordFileInvalid = true;
      }
      if (caldav) {
        const auto absolute = [](const std::string& value) { return std::filesystem::path(value).is_absolute(); };
        const bool hasCert = !draft->clientCertFile.empty();
        const bool hasKey = !draft->clientKeyFile.empty();
        // The cert and the key are only usable as a pair, so a lone one marks the missing side invalid.
        draft->clientCertInvalid = hasCert ? !absolute(draft->clientCertFile) : hasKey;
        draft->clientKeyInvalid = hasKey ? !absolute(draft->clientKeyFile) : hasCert;
      }
      if (vdir) {
        const std::filesystem::path checkPath =
            draft->path.empty() ? calendar::defaultVdirPath() : FileUtils::expandUserPath(draft->path);
        std::error_code ec;
        if (!std::filesystem::exists(checkPath, ec) || !std::filesystem::is_directory(checkPath, ec)) {
          draft->pathInvalid = true;
        }
      }
      if (draft->idInvalid
          || draft->usernameInvalid
          || draft->passwordInvalid
          || draft->passwordFileInvalid
          || draft->clientCertInvalid
          || draft->clientKeyInvalid
          || draft->serverUrlInvalid
          || draft->pathInvalid) {
        showTransientStatus(i18n::tr("settings.calendar-accounts.invalid"), true);
        return;
      }

      std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>> overrides;
      if (draft->creating) {
        overrides.push_back({{"calendar", "enabled"}, true});
      }
      const std::vector<std::string> base = {"calendar", "account", draft->id};

      std::string type = "caldav";
      if (draft->provider == CalendarAccountProvider::Google) {
        type = "google";
      } else if (ics) {
        type = "ics";
      } else if (vdir) {
        type = "vdir";
      }

      overrides.push_back({{base[0], base[1], base[2], "type"}, type});
      overrides.push_back({{base[0], base[1], base[2], "name"}, draft->name});
      overrides.push_back({{base[0], base[1], base[2], "color"}, draft->color});
      overrides.push_back({{base[0], base[1], base[2], "calendars"}, draft->calendars});
      if (caldav) {
        overrides.push_back(
            {{base[0], base[1], base[2], "provider"}, std::string(calendarProviderKey(draft->provider))}
        );
        overrides.push_back({{base[0], base[1], base[2], "username"}, draft->username});
        if (draft->creating) {
          overrides.push_back(
              {{base[0], base[1], base[2], "credential_source"},
               draft->credentialSource == CalendarCredentialSource::File ? std::string("file")
                                                                         : std::string("secret-service")}
          );
          overrides.push_back({{base[0], base[1], base[2], "password_file"}, draft->passwordFile});
        }
        // Plain paths, not secrets, so they stay editable after creation.
        overrides.push_back({{base[0], base[1], base[2], "client_cert_file"}, draft->clientCertFile});
        overrides.push_back({{base[0], base[1], base[2], "client_key_file"}, draft->clientKeyFile});
      }
      if (draft->provider == CalendarAccountProvider::CustomCalDav || ics) {
        overrides.push_back({{base[0], base[1], base[2], "server_url"}, draft->serverUrl});
      }
      if (vdir) {
        overrides.push_back({{base[0], base[1], base[2], "path"}, draft->path});
      }

      // Keys the target provider does not own. They ship in the same commit as the new values: a
      // separate clear would publish an account that is neither the old shape nor the new one.
      std::vector<std::vector<std::string>> staleKeys;
      if (!draft->creating) {
        if (!caldav) {
          staleKeys.push_back({base[0], base[1], base[2], "provider"});
          staleKeys.push_back({base[0], base[1], base[2], "username"});
          staleKeys.push_back({base[0], base[1], base[2], "credential_source"});
          staleKeys.push_back({base[0], base[1], base[2], "password_file"});
          staleKeys.push_back({base[0], base[1], base[2], "client_cert_file"});
          staleKeys.push_back({base[0], base[1], base[2], "client_key_file"});
        }
        if (draft->provider != CalendarAccountProvider::CustomCalDav && !ics) {
          staleKeys.push_back({base[0], base[1], base[2], "server_url"});
        }
        if (!vdir) {
          staleKeys.push_back({base[0], base[1], base[2], "path"});
        }
      }

      std::string connectActivationToken;
      if (connectAfter && m_wayland != nullptr && m_surface != nullptr) {
        connectActivationToken = m_wayland->requestActivationToken(m_surface->wlSurface());
      }

      if (!caldav) {
        if (!m_config->mutateOverrides(overrides, staleKeys, nullptr)) {
          markSettingsWriteError(i18n::tr("settings.calendar-accounts.save-error"));
          return;
        }
        markSettingsWriteSuccess(closeAfter);
        if (connectAfter && m_calendarService != nullptr) {
          DeferredCall::callLater([this, accountId = draft->id, activationToken = std::move(connectActivationToken)] {
            m_calendarService->connectGoogleAccount(accountId, activationToken);
          });
        }
        if (closeAfter && m_editorSheetModal != nullptr) {
          m_editorSheetModal->close();
        }
        return;
      }

      if (m_calendarService == nullptr) {
        markSettingsWriteError(i18n::tr("settings.calendar-accounts.secret-service-error"));
        return;
      }
      std::string password = std::move(draft->password);
      draft->password.clear();
      if (passwordInput != nullptr) {
        passwordInput->setValue("");
      }
      draft->credentialOperationInFlight = true;
      m_calendarService->saveCalDavAccount(
          draft->id, draft->credentialSource, draft->passwordFile, std::move(password),
          [this, overrides = std::move(overrides), staleKeys = std::move(staleKeys)] mutable {
            return m_config->mutateOverrides(overrides, staleKeys, nullptr);
          },
          [this, draft, closeAfter](CalendarService::CredentialOperationResult result) {
            draft->credentialOperationInFlight = false;
            if (result == CalendarService::CredentialOperationResult::MissingCredential) {
              draft->passwordInvalid = true;
              showTransientStatus(i18n::tr("settings.calendar-accounts.invalid"), true);
              if (m_editorSheetModal != nullptr) {
                m_editorSheetModal->rebuildBody();
              }
              return;
            }
            if (result != CalendarService::CredentialOperationResult::Success) {
              markSettingsWriteError(calendarCredentialError(result));
              return;
            }
            m_calendarService->requestRefresh();
            markSettingsWriteSuccess(closeAfter);
            if (closeAfter && m_editorSheetModal != nullptr) {
              m_editorSheetModal->close();
            }
          }
      );
    };

    auto actions = ui::row({
        .align = FlexAlign::Center,
        .justify = FlexJustify::End,
        .gap = Style::spaceSm * scale,
    });
    actions->addChild(
        ui::button({
            .text = i18n::tr("common.actions.cancel"),
            .variant = ButtonVariant::Secondary,
            .minHeight = Style::controlHeight * scale,
            .paddingH = Style::spaceMd * scale,
            .styleRadius = Style::radiusMd,
            .styleRadiusScale = scale,
            .onClick = [this] {
              if (m_editorSheetModal != nullptr) {
                m_editorSheetModal->close();
              }
            },
        })
    );
    const bool google = draft->provider == CalendarAccountProvider::Google;
    if (!draft->creating && google) {
      actions->addChild(
          ui::button({
              .text = i18n::tr("settings.calendar-accounts.save"),
              .glyph = "device-floppy",
              .variant = ButtonVariant::Secondary,
              .minHeight = Style::controlHeight * scale,
              .paddingH = Style::spaceMd * scale,
              .styleRadius = Style::radiusMd,
              .styleRadiusScale = scale,
              .onClick = [persistAccount] { persistAccount(true, false); },
          })
      );
    }
    actions->addChild(
        ui::button({
            .text = google ? i18n::tr("settings.calendar-accounts.save-connect")
                           : i18n::tr("settings.calendar-accounts.save"),
            .glyph = google ? "brand-google" : "device-floppy",
            .variant = ButtonVariant::Primary,
            .minHeight = Style::controlHeight * scale,
            .paddingH = Style::spaceMd * scale,
            .styleRadius = Style::radiusMd,
            .styleRadiusScale = scale,
            .onClick = [persistAccount, google] { persistAccount(true, google); },
        })
    );
    body.addChild(std::move(actions));
  };

  m_editorSheetModal->open(
      settings::SettingsSheetRequest{
          .sheetTitle = title,
          .removeAction = removeAccount,
          .populateSheetBody = std::move(populateSheetBody),
          .scale = scale,
      }
  );
}

void SettingsWindow::openBarWidgetEditorSheet(
    std::string title, std::function<void(Flex&)> populate, std::function<void()> removeAction
) {
  if (m_wayland == nullptr
      || m_renderContext == nullptr
      || m_surface == nullptr
      || m_surface->xdgSurface() == nullptr
      || m_config == nullptr) {
    return;
  }

  if (m_editorSheetModal != nullptr && m_editorSheetModal->isOpen()) {
    m_editorSheetModal->close();
  }
  if (m_widgetAddPopup != nullptr && m_widgetAddPopup->isOpen()) {
    m_widgetAddPopup->close();
  }
  if (m_searchPickerPopup != nullptr && m_searchPickerPopup->isOpen()) {
    m_searchPickerPopup->close();
  }

  if (m_editorSheetModal == nullptr) {
    m_editorSheetModal = std::make_unique<settings::SettingsSheetModal>();
    m_editorSheetModal->initialize(m_modalHost, [this] { dismissOpenSelectDropdown(); });
  }

  const Config& cfg = m_config->config();
  const float scale = uiScale();
  const BarConfig* selectedBar = settings::findBar(cfg, m_selectedBarName);
  const BarMonitorOverride* selectedMonitorOverride = nullptr;
  if (selectedBar != nullptr && !m_selectedMonitorOverride.empty()) {
    selectedMonitorOverride = settings::findMonitorOverride(*selectedBar, m_selectedMonitorOverride);
  }

  auto sctx = makeContentContext(cfg, selectedBar, selectedMonitorOverride);
  // In the sheet, "rebuild" means re-run the body in place; "close" tears the sheet down.
  sctx.requestRebuild = [this] {
    if (m_editorSheetModal != nullptr) {
      m_editorSheetModal->rebuildBody();
    }
  };
  sctx.closeHostedEditor = [this] { DeferredCall::callLater([this] { closeWidgetInspectorPopup(); }); };
  // A rename changes the edited widget's id: apply it, then retitle and rebuild the sheet.
  sctx.renameWidgetInstance =
      [this](
          std::string oldName, std::string newName,
          std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>> referenceOverrides
      ) {
        std::string updatedTitle = newName;
        renameWidgetInstance(std::move(oldName), std::move(newName), std::move(referenceOverrides));
        if (m_config != nullptr) {
          const std::string display = settings::widgetReferenceInfo(m_config->config(), updatedTitle).title;
          if (!display.empty()) {
            updatedTitle = display;
          }
        }
        if (m_editorSheetModal != nullptr) {
          m_editorSheetModal->setSheetTitle(updatedTitle);
          m_editorSheetModal->rebuildBody();
        }
      };

  m_editorSheetFactory = std::make_unique<settings::SettingsControlFactory>(sctx);

  m_editorSheetModal->open(
      settings::SettingsSheetRequest{
          .sheetTitle = std::move(title),
          .removeAction = std::move(removeAction),
          .populateSheetBody = std::move(populate),
          .scale = scale,
      }
  );
}

void SettingsWindow::openWidgetInspectorEditor(std::vector<std::string> laneListPath, std::string widgetName) {
  DeferredCall::callLater([this, laneListPath = std::move(laneListPath), widgetName = std::move(widgetName)] mutable {
    m_editingWidgetName = widgetName;
    m_editingCapsuleGroupId.clear();
    m_renamingWidgetName.clear();
    m_pendingDeleteWidgetName.clear();
    m_pendingDeleteWidgetSettingPath.clear();
    m_editorSheetListPath = std::move(laneListPath);
    std::string title = widgetName;
    if (m_config != nullptr) {
      const std::string display = settings::widgetReferenceInfo(m_config->config(), widgetName).title;
      if (!display.empty()) {
        title = display;
      }
    }
    openBarWidgetEditorSheet(std::move(title), [this](Flex& body) {
      if (m_editorSheetFactory == nullptr) {
        return;
      }
      auto ctx = settings::makeBarWidgetEditorContext(*m_editorSheetFactory);
      settings::buildWidgetInspectorBody(body, m_editorSheetListPath, ctx);
    });
  });
}

void SettingsWindow::openCapsuleGroupEditor(std::vector<std::string> laneListPath, std::string groupId) {
  DeferredCall::callLater([this, laneListPath = std::move(laneListPath), groupId = std::move(groupId)] mutable {
    m_editingCapsuleGroupId = std::move(groupId);
    m_editingWidgetName.clear();
    m_renamingWidgetName.clear();
    m_pendingDeleteWidgetName.clear();
    m_pendingDeleteWidgetSettingPath.clear();
    m_editorSheetListPath = std::move(laneListPath);
    openBarWidgetEditorSheet(i18n::tr("settings.entities.widget.group.title"), [this](Flex& body) {
      if (m_editorSheetFactory == nullptr) {
        return;
      }
      auto ctx = settings::makeBarWidgetEditorContext(*m_editorSheetFactory);
      settings::buildCapsuleGroupBody(body, m_editorSheetListPath, ctx);
    });
  });
}

void SettingsWindow::openPluginSourceCreateEditor(std::optional<PluginSourceConfig> existing) {
  DeferredCall::callLater([this, existing = std::move(existing)] {
    if (m_config == nullptr || m_pluginManager == nullptr) {
      return;
    }

    auto draft = std::make_shared<PluginSourceDraft>();
    if (existing.has_value()) {
      draft->kind = existing->kind;
      draft->name = existing->name;
      draft->location = existing->location;
      draft->enabled = existing->enabled;
      draft->editing = true;
    }
    const bool nameLocked = draft->editing;
    const bool fieldsLocked = draft->editing && isDefaultPluginSourceName(draft->name);
    const std::string title = draft->editing ? i18n::tr("settings.plugins.sources.edit-title")
                                             : i18n::tr("settings.plugins.sources.add-title");

    std::function<void()> removeAction;
    if (draft->editing && !isDefaultPluginSourceName(draft->name)) {
      removeAction = [this, name = draft->name] {
        if (m_pluginManager == nullptr) {
          return;
        }
        m_pluginManager->removeSource(name);
        markPluginListDirty();
        markSettingsWriteSuccess(false);
        DeferredCall::callLater([this] {
          if (m_editorSheetModal != nullptr) {
            m_editorSheetModal->close();
          }
          requestSceneRebuild();
        });
      };
    }

    openBarWidgetEditorSheet(
        title,
        [this, draft, nameLocked, fieldsLocked](Flex& body) {
          const float scale = uiScale();
          auto addField = [scale](Flex& parent, const std::string& label, std::unique_ptr<Node> control) {
            auto field = ui::column({
                .align = FlexAlign::Stretch,
                .gap = Style::spaceXs * scale,
            });
            field->addChild(
                ui::label({
                    .text = label,
                    .fontSize = Style::fontSizeCaption * scale,
                    .fontWeight = FontWeight::Medium,
                    .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                })
            );
            field->addChild(std::move(control));
            parent.addChild(std::move(field));
          };

          if (!draft->error.empty()) {
            body.addChild(
                ui::label({
                    .text = draft->error,
                    .fontSize = Style::fontSizeCaption * scale,
                    .fontWeight = FontWeight::Medium,
                    .color = colorSpecFromRole(ColorRole::Error),
                })
            );
          }

          addField(
              body, i18n::tr("settings.plugins.sources.kind-label"),
              ui::segmented({
                  .options =
                      std::vector<ui::SegmentedOption>{
                          {.label = i18n::tr("settings.plugins.sources.kind.git"), .glyph = "brand-git"},
                          {.label = i18n::tr("settings.plugins.sources.kind.path"), .glyph = "folder"},
                      },
                  .selectedIndex = pluginSourceKindIndex(draft->kind),
                  .scale = scale,
                  .enabled = !fieldsLocked,
                  .equalSegmentWidths = true,
                  .onChange =
                      [this, draft](std::size_t index) {
                        draft->kind = index == 1 ? PluginSourceKind::Path : PluginSourceKind::Git;
                        draft->error.clear();
                        if (m_editorSheetModal != nullptr) {
                          m_editorSheetModal->rebuildBody();
                        }
                      },
                  .configure =
                      [](Segmented& seg) {
                        if (seg.focusArea() != nullptr) {
                          // Stable key so rebuildBody can restore Left/Right focus after kind changes.
                          seg.focusArea()->setTabFocusKey("plugin-source-kind");
                        }
                      },
              })
          );

          Input* nameInput = nullptr;
          addField(
              body, i18n::tr("settings.plugins.sources.name-label"),
              ui::input({
                  .out = &nameInput,
                  .value = draft->name,
                  .placeholder = i18n::tr("settings.plugins.sources.name-placeholder"),
                  .invalid = draft->nameInvalid,
                  .enabled = !nameLocked,
                  .onChange = [draft](const std::string& value) {
                    draft->name = value;
                    draft->nameInvalid = false;
                    draft->error.clear();
                  },
              })
          );

          Input* locationInput = nullptr;
          addField(
              body, i18n::tr("settings.plugins.sources.location-label"),
              ui::input({
                  .out = &locationInput,
                  .value = draft->location,
                  .placeholder = draft->kind == PluginSourceKind::Git
                      ? i18n::tr("settings.plugins.sources.location-placeholder-git")
                      : i18n::tr("settings.plugins.sources.location-placeholder-path"),
                  .invalid = draft->locationInvalid,
                  .enabled = !fieldsLocked,
                  .onChange = [draft](const std::string& value) {
                    draft->location = value;
                    draft->locationInvalid = false;
                    draft->error.clear();
                  },
              })
          );

          auto actions = ui::row({
              .align = FlexAlign::Center,
              .justify = FlexJustify::End,
              .gap = Style::spaceSm * scale,
              .fillWidth = true,
          });
          actions->addChild(
              ui::button({
                  .text = i18n::tr("common.actions.cancel"),
                  .fontSize = Style::fontSizeCaption * scale,
                  .variant = ButtonVariant::Default,
                  .onClick = [this] {
                    if (m_editorSheetModal != nullptr) {
                      m_editorSheetModal->close();
                    }
                  },
              })
          );
          actions->addChild(
              ui::button({
                  .text = draft->editing ? i18n::tr("settings.plugins.sources.save")
                                         : i18n::tr("settings.plugins.sources.add"),
                  .glyph = draft->editing ? "device-floppy" : "add",
                  .fontSize = Style::fontSizeCaption * scale,
                  .glyphSize = Style::fontSizeBody * scale,
                  .variant = ButtonVariant::Primary,
                  .onClick = [this, draft, nameInput, locationInput] {
                    if (m_config == nullptr || m_pluginManager == nullptr) {
                      return;
                    }
                    draft->name = StringUtils::trim(nameInput != nullptr ? nameInput->value() : draft->name);
                    draft->location =
                        StringUtils::trim(locationInput != nullptr ? locationInput->value() : draft->location);
                    draft->nameInvalid = false;
                    draft->locationInvalid = false;
                    draft->error.clear();

                    if (!isValidPluginSourceName(draft->name)) {
                      draft->nameInvalid = true;
                      draft->error = i18n::tr("settings.plugins.sources.errors.invalid-name");
                    } else if (!draft->editing && pluginSourceNameExists(m_config->config(), draft->name)) {
                      draft->nameInvalid = true;
                      draft->error = i18n::tr("settings.plugins.sources.errors.duplicate-name");
                    } else if (draft->location.empty()) {
                      draft->locationInvalid = true;
                      draft->error = i18n::tr("settings.plugins.sources.errors.location-required");
                    }

                    if (!draft->error.empty()) {
                      if (m_editorSheetModal != nullptr) {
                        m_editorSheetModal->rebuildBody();
                      }
                      return;
                    }

                    m_pluginManager->addSource(
                        PluginSourceConfig{
                            .kind = draft->kind,
                            .name = draft->name,
                            .location = draft->location,
                            .enabled = draft->enabled,
                        }
                    );
                    markPluginListDirty();
                    markSettingsWriteSuccess(false);
                    DeferredCall::callLater([this] {
                      if (m_editorSheetModal != nullptr) {
                        m_editorSheetModal->close();
                      }
                      requestSceneRebuild();
                    });
                  },
              })
          );
          body.addChild(std::move(actions));
        },
        std::move(removeAction)
    );
  });
}

void SettingsWindow::openPluginSettingsEditor(std::string pluginId) {
  DeferredCall::callLater([this, pluginId = std::move(pluginId)] mutable {
    if (m_config == nullptr) {
      return;
    }
    const auto* manifest = scripting::PluginRegistry::instance().findManifest(pluginId);
    if (manifest == nullptr || !settings::pluginHasSettings(*manifest)) {
      return;
    }

    m_editingWidgetName.clear();
    m_editingCapsuleGroupId.clear();
    m_renamingWidgetName.clear();
    m_pendingDeleteWidgetName.clear();
    m_pendingDeleteWidgetSettingPath.clear();
    m_editorSheetListPath.clear();

    const std::string title = manifest->name.empty() ? pluginId : manifest->name;
    openBarWidgetEditorSheet(title, [this, pluginId](Flex& body) {
      if (m_config == nullptr || m_editorSheetFactory == nullptr) {
        return;
      }
      const auto* currentManifest = scripting::PluginRegistry::instance().findManifest(pluginId);
      if (currentManifest == nullptr) {
        return;
      }
      settings::buildPluginSettingsEditor(
          body, m_config->config(), *m_editorSheetFactory, pluginId, *currentManifest, m_showAdvanced, uiScale()
      );
    });
  });
}

void SettingsWindow::openPluginStore() {
  if (m_config == nullptr || m_pluginManager == nullptr) {
    return;
  }
  // Refresh the browsable catalog off the UI thread (throttled) and read it there too:
  // discoverCatalog clones on first browse and lazy-fetches catalog blobs from the
  // blobless clone, both network-bound. Only the sheet build runs on the main thread.
  auto* manager = m_pluginManager;
  PluginsConfig pluginsSnapshot = m_config->config().plugins;
  const std::weak_ptr<void> aliveGuard = m_aliveGuard;
  std::thread([this, manager, aliveGuard, pluginsSnapshot = std::move(pluginsSnapshot)] mutable {
    manager->fetchStaleCatalogs(pluginsSnapshot);

    const auto activePlugins = manager->list(pluginsSnapshot, scripting::CatalogAccess::Network);
    std::unordered_map<std::string, std::string> owners;
    for (const auto& plugin : activePlugins) {
      owners.emplace(plugin.id, plugin.source);
    }
    std::vector<settings::StoreCatalogEntry> catalog;
    for (const auto& source : pluginsSnapshot.sources) {
      if (!source.enabled) {
        continue;
      }
      auto result = scripting::discoverCatalog(source, scripting::CatalogAccess::Network);
      if (!result.ok) {
        continue;
      }
      for (auto& entry : result.entries) {
        const auto owner = owners.find(entry.id);
        if (owner == owners.end() || owner->second != source.name) {
          continue;
        }
        catalog.push_back(
            settings::StoreCatalogEntry{
                .entry = std::move(entry),
                .source = source.name,
                .sourceConfig = source,
            }
        );
      }
    }

    DeferredCall::callLater([this, aliveGuard, catalog = std::move(catalog), owners = std::move(owners)] mutable {
      if (aliveGuard.expired()) {
        return;
      }
      if (m_wayland == nullptr
          || m_renderContext == nullptr
          || m_surface == nullptr
          || m_surface->xdgSurface() == nullptr
          || m_config == nullptr
          || m_pluginManager == nullptr) {
        return;
      }

      if (m_editorSheetModal != nullptr && m_editorSheetModal->isOpen()) {
        m_editorSheetModal->close();
      }

      const float scale = uiScale();
      auto catalogOwners = std::make_shared<std::unordered_map<std::string, std::string>>(std::move(owners));

      auto catalogLookup = std::make_shared<std::unordered_map<std::string, settings::StoreCatalogEntry>>();
      for (const auto& entry : catalog) {
        catalogLookup->emplace(entry.entry.id, entry);
      }

      auto storeContent = std::make_shared<settings::PluginStoreContent>(
          std::move(catalog), m_config,
          settings::PluginStoreCallbacks{
              .setEnabled =
                  [this, catalogLookup](std::string id, bool enable) {
                    if (m_pluginManager == nullptr) {
                      return;
                    }
                    if (enable) {
                      (void)m_pluginManager->enable(id);
                      ++m_pluginListRefreshGeneration;
                      m_pluginListDirty = false;
                      auto existing = std::ranges::find_if(m_pluginList, [&](const auto& p) { return p.id == id; });
                      if (existing != m_pluginList.end()) {
                        existing->enabled = true;
                      } else {
                        scripting::PluginStatus placeholder{.id = id, .name = id, .enabled = true};
                        if (auto it = catalogLookup->find(id); it != catalogLookup->end()) {
                          placeholder.name = it->second.entry.name;
                          placeholder.version = it->second.entry.version;
                          placeholder.icon = it->second.entry.icon;
                          placeholder.description = it->second.entry.description;
                          placeholder.source = it->second.source;
                        }
                        m_pluginList.push_back(std::move(placeholder));
                      }
                    } else {
                      m_pluginManager->disable(id);
                      m_pluginListDirty = true;
                    }
                    // Keep the store open, rebuild the sheet body so Add swaps to the install spinner.
                    requestContentRebuild(/*refreshRegistry=*/false, /*rebuildEditorSheet=*/true);
                  },
              .isEnabling = [this](
                                const std::string& id
                            ) { return m_pluginManager != nullptr && m_pluginManager->isEnabling(id); },
              .isInstalled = [this](
                                 const std::string& id
                             ) { return m_pluginManager != nullptr && m_pluginManager->isMaterialized(id); },
              .ownsPlugin =
                  [this](const std::string& id, const std::string& source) {
                    const auto plugin = std::ranges::find(m_pluginList, id, &scripting::PluginStatus::id);
                    return plugin == m_pluginList.end() || plugin->source == source;
                  },
              .scale = scale,
          },
          &m_pluginFileCache, &m_pluginStoreScrollState, m_pluginRecommendations
      );

      if (m_pluginRecommendations != nullptr) {
        m_pluginRecommendations->setOnChanged([weak = std::weak_ptr(storeContent)] {
          if (const auto content = weak.lock()) {
            content->onRecommendationsChanged();
          }
        });
        m_pluginRecommendations->fetchMetrics();
      }

      m_pluginFileCache.setOnReady([storeContent](
                                       const std::string& pluginId, const std::string& filename, const std::string& path
                                   ) { storeContent->onFileReady(pluginId, filename, path); });

      if (m_editorSheetModal == nullptr) {
        m_editorSheetModal = std::make_unique<settings::SettingsSheetModal>();
        m_editorSheetModal->initialize(m_modalHost, [this] { dismissOpenSelectDropdown(); });
      }

      storeContent->setOnRebuildNeeded([this] {
        if (m_pluginStoreSheetOpen && m_editorSheetModal != nullptr) {
          m_editorSheetModal->rebuildBody();
        }
      });
      storeContent->setOnLayoutNeeded([this] {
        if (m_pluginStoreSheetOpen && m_editorSheetModal != nullptr) {
          m_editorSheetModal->requestLayout();
        }
      });

      m_editorSheetModal->open(
          settings::SettingsSheetRequest{
              .sheetTitle = i18n::tr("settings.plugins.store.title"),
              .removeAction = nullptr,
              .createLeadingAction = [storeContent, scale] -> std::unique_ptr<Node> {
                if (!storeContent->isDetailView()) {
                  return nullptr;
                }
                return ui::button({
                    .glyph = Style::rtl() ? "chevron-right" : "chevron-left",
                    .glyphSize = Style::fontSizeBody * scale,
                    .variant = ButtonVariant::Ghost,
                    .tooltip = i18n::tr("settings.plugins.store.back-to-catalog"),
                    .minWidth = Style::controlHeightSm * scale,
                    .minHeight = Style::controlHeightSm * scale,
                    .padding = Style::spaceXs * scale,
                    .styleRadius = Style::radiusMd,
                    .styleRadiusScale = scale,
                    .onClick = [storeContent] { storeContent->closeDetail(); },
                });
              },
              .createHeaderAction = [this, storeContent, scale] -> std::unique_ptr<Node> {
                const auto pageUrl = storeContent->detailPageUrl();
                const auto sourceUrl = storeContent->detailSourceUrl();
                if (!pageUrl.has_value() && !sourceUrl.has_value()) {
                  return nullptr;
                }
                auto actions = ui::row({.align = FlexAlign::Center, .gap = Style::spaceXs * scale});
                if (pageUrl.has_value()) {
                  actions->addChild(
                      ui::button({
                          .glyph = "external-link",
                          .glyphSize = Style::fontSizeBody * scale,
                          .variant = ButtonVariant::Ghost,
                          .tooltip = i18n::tr("settings.plugins.store.open-page"),
                          .minWidth = Style::controlHeightSm * scale,
                          .minHeight = Style::controlHeightSm * scale,
                          .padding = Style::spaceXs * scale,
                          .styleRadius = Style::radiusMd,
                          .styleRadiusScale = scale,
                          .onClick = [this, url = *pageUrl] { openBrowserUrl(url); },
                      })
                  );
                }
                if (sourceUrl.has_value()) {
                  actions->addChild(
                      ui::button({
                          .glyph = "brand-git",
                          .glyphSize = Style::fontSizeBody * scale,
                          .variant = ButtonVariant::Ghost,
                          .tooltip = i18n::tr("settings.plugins.store.open-source"),
                          .minWidth = Style::controlHeightSm * scale,
                          .minHeight = Style::controlHeightSm * scale,
                          .padding = Style::spaceXs * scale,
                          .styleRadius = Style::radiusMd,
                          .styleRadiusScale = scale,
                          .onClick = [this, url = *sourceUrl] { openBrowserUrl(url); },
                      })
                  );
                }
                return actions;
              },
              .populateSheetBody =
                  [storeContent, this, scale](Flex& body) {
                    if (m_renderContext == nullptr) {
                      return;
                    }
                    if (m_config != nullptr && m_config->config().shell.offlineMode) {
                      body.addChild(
                          settings::makeOfflineModeNotice(
                              scale, i18n::tr("settings.window.offline-mode-notice.plugin-store")
                          )
                      );
                    }
                    storeContent->populateBody(body, m_surface->renderTarget().renderer());
                  },
              .scale = scale,
              .minWidth = 800.0F,
              .maxWidth = 1100.0F,
              .parentFraction = 0.85F,
              .fillParentHeight = true,
              .scrollableBody = false,
              .onCloseRequested = [storeContent] -> bool {
                if (storeContent->isDetailView()) {
                  storeContent->closeDetail();
                  return true;
                }
                return false;
              },
              .preDispatchKeyboard =
                  [storeContent, this](const KeyboardEvent& event) {
                    InputArea* focused = m_editorSheetModal != nullptr ? m_editorSheetModal->focusedArea() : nullptr;
                    return storeContent->handleKeyEvent(
                        event.sym, event.modifiers, event.pressed, event.preedit, focused
                    );
                  },
              .onClosed =
                  [storeContent, this] {
                    storeContent->detachGrid();
                    m_pluginFileCache.setOnReady(nullptr);
                    storeContent->setOnRebuildNeeded(nullptr);
                    storeContent->setOnLayoutNeeded(nullptr);
                    m_pluginStoreSheetOpen = false;
                  },
          }
      );
      m_pluginStoreSheetOpen = m_editorSheetModal->isOpen();
    });
  }).detach();
}

void SettingsWindow::openCommunityTemplateStore() {
  if (m_config == nullptr
      || m_wayland == nullptr
      || m_renderContext == nullptr
      || m_surface == nullptr
      || m_surface->xdgSurface() == nullptr) {
    return;
  }

  if (m_editorSheetModal != nullptr && m_editorSheetModal->isOpen()) {
    m_editorSheetModal->close();
  }

  if (m_editorSheetModal == nullptr) {
    m_editorSheetModal = std::make_unique<settings::SettingsSheetModal>();
    m_editorSheetModal->initialize(m_modalHost, [this] { dismissOpenSelectDropdown(); });
  }

  const float scale = uiScale();
  auto catalog = aurora::theme::CommunityTemplateService::availableTemplates();
  std::unordered_set<std::string> selectedIds(
      m_config->config().theme.templates.communityIds.begin(), m_config->config().theme.templates.communityIds.end()
  );

  auto storeContent = std::make_shared<settings::TemplateStoreContent>(
      std::move(catalog), std::move(selectedIds), m_config,
      settings::TemplateStoreCallbacks{
          .setSelected = [this](
                             std::vector<std::string> ids
                         ) { setSettingOverride({"theme", "templates", "community_ids"}, std::move(ids)); },
          .openBrowserUrl = [this](const std::string& url) { openBrowserUrl(url); },
          .scale = scale,
      }
  );

  storeContent->setOnRebuildNeeded([this] {
    if (m_editorSheetModal != nullptr) {
      m_editorSheetModal->rebuildBody();
    }
  });

  m_editorSheetModal->open(
      settings::SettingsSheetRequest{
          .sheetTitle = i18n::tr("settings.templates.store.title"),
          .removeAction = nullptr,
          .createHeaderAction = nullptr,
          .populateSheetBody =
              [storeContent, this, scale](Flex& body) {
                if (m_renderContext == nullptr) {
                  return;
                }
                if (m_config != nullptr && m_config->config().shell.offlineMode) {
                  body.addChild(
                      settings::makeOfflineModeNotice(
                          scale, i18n::tr("settings.window.offline-mode-notice.template-store")
                      )
                  );
                }
                storeContent->populateBody(body, m_surface->renderTarget().renderer());
              },
          .scale = scale,
          .minWidth = 720.0F,
          .maxWidth = 1000.0F,
          .parentFraction = 0.85F,
          .fillParentHeight = true,
          .scrollableBody = false,
          .preDispatchKeyboard =
              [storeContent, this](const KeyboardEvent& event) {
                InputArea* focused = m_editorSheetModal != nullptr ? m_editorSheetModal->focusedArea() : nullptr;
                return storeContent->handleKeyEvent(event.sym, event.modifiers, event.pressed, event.preedit, focused);
              },
      }
  );
}

void SettingsWindow::closeWidgetInspectorPopup() {
  if (m_editorSheetModal != nullptr) {
    m_editorSheetModal->close();
  }
  m_editorSheetFactory.reset();
  m_editingWidgetName.clear();
  m_editingCapsuleGroupId.clear();
  requestContentRebuild();
}

void SettingsWindow::saveSupportReport() {
  if (m_config == nullptr) {
    return;
  }

  FileDialogOptions options;
  options.mode = FileDialogMode::Save;
  options.defaultFilename = "aurora-support-report.toml";
  options.title = i18n::tr("settings.window.support-report-title");
  options.extensions = {".toml"};

  const bool opened = FileDialog::open(std::move(options), [this](std::optional<std::filesystem::path> result) {
    if (!result.has_value() || m_config == nullptr) {
      return;
    }

    auto path = *result;
    if (path.extension().empty()) {
      path += ".toml";
    }

    const std::string content = m_config->buildSupportReport();
    if (!writeTextFileAtomic(path, content)) {
      m_statusMessage = i18n::tr("settings.errors.support-report");
      m_statusIsError = true;
      requestSceneRebuild();
      return;
    }

    m_statusMessage = i18n::tr("settings.window.support-report-saved");
    m_statusIsError = false;
    requestSceneRebuild();
  });

  if (!opened) {
    m_statusMessage = i18n::tr("settings.errors.support-report");
    m_statusIsError = true;
    requestSceneRebuild();
  }
}

void SettingsWindow::saveConfigExport(
    settings::ConfigExportMode mode, aurora::config::CredentialExportMode credentials
) {
  if (m_config == nullptr) {
    return;
  }

  const bool fullEffective = mode == settings::ConfigExportMode::FullEffective;

  FileDialogOptions options;
  options.mode = FileDialogMode::Save;
  options.defaultFilename = fullEffective ? "aurora-full-config.toml" : "aurora-config.toml";
  options.title = fullEffective ? i18n::tr("settings.export-config.full-effective-save-title")
                                : i18n::tr("settings.export-config.merged-user-save-title");
  options.extensions = {".toml"};

  const bool opened =
      FileDialog::open(std::move(options), [this, mode, credentials](std::optional<std::filesystem::path> result) {
        if (!result.has_value() || m_config == nullptr) {
          return;
        }

        auto path = *result;
        if (path.extension().empty()) {
          path += ".toml";
        }

        const std::string content = mode == settings::ConfigExportMode::FullEffective
            ? m_config->buildEffectiveConfig(credentials)
            : m_config->buildMergedUserConfig(credentials);
        if (!writeTextFileAtomic(path, content)) {
          m_statusMessage = i18n::tr("settings.errors.export-config");
          m_statusIsError = true;
          requestSceneRebuild();
          return;
        }

        m_statusMessage = i18n::tr("settings.window.export-config-saved");
        m_statusIsError = false;
        requestSceneRebuild();
      });

  if (!opened) {
    m_statusMessage = i18n::tr("settings.errors.export-config");
    m_statusIsError = true;
    requestSceneRebuild();
  }
}

void SettingsWindow::openThemeExportDialog() {
  if (m_surface == nullptr || m_config == nullptr) return;
  FileDialogOptions options;
  options.mode = FileDialogMode::Save;
  options.title = i18n::tr("settings.schema.panels.control-center-theme-export.title");
  options.defaultFilename = "aurora-theme.toml";
  options.extensions = {".toml"};
  const bool opened = FileDialog::open(std::move(options), [this](std::optional<std::filesystem::path> picked) {
    if (!picked.has_value() || m_config == nullptr) return;
    const auto& cfg = m_config->config();
    toml::table root;
    // [theme]
    {
      toml::table t;
      t.insert_or_assign("mode", std::string(enumToKey(kThemeModes, cfg.theme.mode)));
      t.insert_or_assign("shell_mode", std::string(enumToKey(kShellThemeModes, cfg.theme.shellMode)));
      t.insert_or_assign("source", std::string(enumToKey(kPaletteSources, cfg.theme.source)));
      t.insert_or_assign("builtin", cfg.theme.builtinPalette);
      t.insert_or_assign("community_palette", cfg.theme.communityPalette);
      t.insert_or_assign("custom_palette", cfg.theme.customPalette);
      t.insert_or_assign("wallpaper_scheme", cfg.theme.wallpaperScheme);
      t.insert_or_assign("pure_black_dark", cfg.theme.pureBlackDark);
      t.insert_or_assign("sync_color_scheme", cfg.theme.syncColorScheme);
      t.insert_or_assign("terminal_colors", std::string(enumToKey(kTerminalColorsOptions, cfg.theme.terminalColors)));
      if (!cfg.theme.paletteEdits.empty()) {
        toml::table edits;
        for (const auto& [k,v] : cfg.theme.paletteEdits) edits.insert_or_assign(k, v);
        t.insert_or_assign("palette_edits", std::move(edits));
      }
      if (!cfg.theme.paletteEditsLight.empty()) {
        toml::table edits;
        for (const auto& [k,v] : cfg.theme.paletteEditsLight) edits.insert_or_assign(k, v);
        t.insert_or_assign("palette_edits_light", std::move(edits));
      }
      root.insert_or_assign("theme", std::move(t));
    }
    // [visual_pack.effect_overrides]
    {
      const auto& e = cfg.visualPack.effectOverrides;
      toml::table eo;
      auto putf=[&](const char* k, std::optional<float> v){ if (v.has_value()) eo.insert_or_assign(k, static_cast<double>(*v)); };
      auto putb=[&](const char* k, std::optional<bool> v){ if (v.has_value()) eo.insert_or_assign(k, *v); };
      putb("enabled", e.enabled); if (e.activePreset.has_value()) eo.insert_or_assign("active_preset", *e.activePreset);
      putf("master_intensity", e.masterIntensity); putf("glow_intensity", e.glowIntensity); putf("glow_size", e.glowSize);
      if (e.glowColor.has_value()) eo.insert_or_assign("glow_color", colorSpecToConfigString(*e.glowColor));
      putf("wash_intensity", e.washIntensity); putf("wash_size", e.washSize);
      if (e.washColor.has_value()) eo.insert_or_assign("wash_color", colorSpecToConfigString(*e.washColor));
      putb("text_glow_enabled", e.textGlowEnabled); putf("text_glow_intensity", e.textGlowIntensity);
      putb("nav_glow_enabled", e.navGlowEnabled); putf("glass_intensity", e.glassIntensity); putf("glass_opacity", e.glassOpacity);
      putf("border_alpha", e.borderAlpha); putf("border_width", e.borderWidth); putf("radius_scale", e.radiusScale);
      putf("softness", e.softness); putf("hue_shift", e.hueShift); putf("saturation", e.saturation); putf("lightness", e.lightness);
      toml::table vp; vp.insert_or_assign("effect_overrides", std::move(eo));
      root.insert_or_assign("visual_pack", std::move(vp));
    }
    // [control_center.navigation]
    {
      const auto& n = cfg.controlCenter.navigation;
      toml::table nav;
      nav.insert_or_assign("enabled", n.enabled);
      nav.insert_or_assign("position", std::string(enumToKey(kControlCenterNavPositions, n.position)));
      nav.insert_or_assign("mode", std::string(enumToKey(kControlCenterSidebarModes, n.mode)));
      nav.insert_or_assign("show_labels", n.showLabels);
      nav.insert_or_assign("icon_size", static_cast<double>(n.iconSize));
      nav.insert_or_assign("label_size", static_cast<double>(n.labelSize));
      nav.insert_or_assign("background_opacity", static_cast<double>(n.backgroundOpacity));
      nav.insert_or_assign("icon_pack", n.iconPack);
      if (n.backgroundColor.has_value()) nav.insert_or_assign("background", colorSpecToConfigString(*n.backgroundColor));
      if (n.borderColor.has_value()) nav.insert_or_assign("border", colorSpecToConfigString(*n.borderColor));
      if (n.textColor.has_value()) nav.insert_or_assign("text_color", colorSpecToConfigString(*n.textColor));
      if (n.activeColor.has_value()) nav.insert_or_assign("active_color", colorSpecToConfigString(*n.activeColor));
      toml::array items;
      for (const auto& item : n.items) {
        toml::table it;
        it.insert_or_assign("id", item.id);
        if (!item.glyph.empty()) it.insert_or_assign("glyph", item.glyph);
        if (!item.label.empty()) it.insert_or_assign("label", item.label);
        it.insert_or_assign("visible", item.visible);
        if (item.iconSize > 0.0F) it.insert_or_assign("icon_size", static_cast<double>(item.iconSize));
        if (item.labelSize > 0.0F) it.insert_or_assign("label_size", static_cast<double>(item.labelSize));
        if (item.color.has_value()) it.insert_or_assign("color", colorSpecToConfigString(*item.color));
        items.push_back(std::move(it));
      }
      nav.insert_or_assign("items", std::move(items));
      toml::table cc; cc.insert_or_assign("navigation", std::move(nav));
      root.insert_or_assign("control_center", std::move(cc));
    }
    std::ostringstream ss; ss << root;
    std::error_code ec;
    std::filesystem::create_directories(picked->parent_path(), ec);
    if (!writeTextFileAtomic(*picked, ss.str())) {
      m_statusMessage = i18n::tr("settings.schema.panels.control-center-theme-export.error");
      m_statusIsError = true;
      requestSceneRebuild();
      return;
    }
    m_statusMessage = i18n::tr("settings.schema.panels.control-center-theme-export.success");
    m_statusIsError = false;
    requestSceneRebuild();
  });
  if (!opened) {
    m_statusMessage = i18n::tr("settings.schema.panels.control-center-theme-export.error");
    m_statusIsError = true;
    requestSceneRebuild();
  }
}

void SettingsWindow::openThemeImportDialog() {
  if (m_config == nullptr) return;
  FileDialogOptions options;
  options.mode = FileDialogMode::Open;
  options.title = i18n::tr("settings.schema.panels.control-center-theme-import.title");
  options.extensions = {".toml"};
  const bool opened = FileDialog::open(std::move(options), [this](std::optional<std::filesystem::path> picked) {
    if (!picked.has_value() || m_config == nullptr) return;
    toml::table imported;
    try { imported = toml::parse_file(picked->string()); }
    catch (const toml::parse_error& e) {
      notify::error("Aurora", i18n::tr("settings.schema.panels.control-center-theme-import.error"), e.what());
      return;
    }
    const auto configDir = m_config->configDirPath();
    if (configDir.empty()) return;
    std::error_code ec;
    std::filesystem::create_directories(configDir, ec);
    const auto themePath = std::filesystem::path(configDir) / "theme.toml";
    const auto backupPath = std::filesystem::path(configDir) / "theme.toml.bak";
    if (std::filesystem::exists(themePath, ec)) std::filesystem::copy_file(themePath, backupPath, std::filesystem::copy_options::overwrite_existing, ec);
    std::ostringstream ss; ss << imported;
    if (!writeTextFileAtomic(themePath, ss.str())) {
      notify::error("Aurora", i18n::tr("settings.schema.panels.control-center-theme-import.error"), themePath.string());
      return;
    }
    // Clear covered keys in settings.toml so imported theme is effective after restart.
    std::vector<std::vector<std::string>> clear;
    auto clearTable = [&](const toml::table& t, std::vector<std::string> base, auto&& self) -> void {
      for (const auto& [k, node] : t) {
        auto p = base; p.push_back(std::string(k.str()));
        if (node.is_table()) self(*node.as_table(), p, self);
        else clear.push_back(p);
      }
    };
    if (const auto* t = imported["theme"].as_table()) clearTable(*t, {"theme"}, clearTable);
    if (const auto* vp = imported["visual_pack"].as_table()) {
      if (const auto* eo = (*vp)["effect_overrides"].as_table()) clearTable(*eo, {"visual_pack","effect_overrides"}, clearTable);
    }
    if (const auto* cc = imported["control_center"].as_table()) {
      if (const auto* nav = (*cc)["navigation"].as_table()) clearTable(*nav, {"control_center","navigation"}, clearTable);
      if (const auto* nav = (*cc)["bottom_nav"].as_table()) clearTable(*nav, {"control_center","navigation"}, clearTable);
    }
    bool changed = false;
    m_config->clearOverrides(clear, &changed);
    m_statusMessage = i18n::tr("settings.schema.panels.control-center-theme-import.success");
    m_statusIsError = false;
    requestSceneRebuild();
  });
  if (!opened) {
    m_statusMessage = i18n::tr("settings.schema.panels.control-center-theme-import.error");
    m_statusIsError = true;
    requestSceneRebuild();
  }
}
