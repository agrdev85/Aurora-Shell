#include "config/preset_manager.h"
#include "i18n/i18n.h"
#include "notification/notifications.h"
#include "shell/dialogs/file_dialog.h"
#include "shell/settings/settings_registry.h"
#include "shell/settings/settings_registry_common.h"
#include "system/process.h"

#include <filesystem>
#include <string_view>

namespace settings::registry {

  void addPresetSettings(std::vector<SettingEntry>& entries, const Config&, const RegistryEnvironment& env) {
    using i18n::tr;
    const auto configDir = env.configDirPath;
    const auto backupsDir = configDir / "backups";
    const auto stateDir = env.stateDirPath;

    entries.push_back(makeEntry(
        SettingsSection::System, "presets", tr("settings.schema.system.presets.label"),
        tr("settings.schema.system.presets.description"), {"_runtime", "preset", "export"},
        ButtonSetting{
            .label = tr("settings.schema.system.presets.export"),
            .action = [configDir] {
              const auto out = configDir / "exported.aurora-preset.toml";
              auto r = aurora::config::PresetManager::exportPreset(configDir, configDir.parent_path() / "state" / "aurora" / "settings.toml", out, aurora::config::PresetExportMode::Merged, aurora::config::CredentialExportMode::Omit);
              if (!r.ok) notify::error("Aurora", tr("settings.schema.system.presets.error"), r.message);
              else notify::info("Aurora", tr("settings.schema.system.presets.exported"), r.message);
            },
            .glyph = "save",
        },
        "preset export backup", true
    ));

    entries.push_back(makeEntry(
        SettingsSection::System, "presets", tr("settings.schema.system.presets.import.label"),
        tr("settings.schema.system.presets.import.description"), {"_runtime", "preset", "import"},
        ButtonSetting{
            .label = tr("settings.schema.system.presets.import"),
            .action = [configDir] {
              FileDialogOptions options;
              options.mode = FileDialogMode::Open;
              options.title = tr("settings.schema.system.presets.import");
              options.extensions = {".toml"};
              (void)FileDialog::open(std::move(options), [configDir](std::optional<std::filesystem::path> picked) {
                if (!picked.has_value()) {
                  return;
                }
                auto r = aurora::config::PresetManager::importPreset(configDir, *picked);
                if (!r.ok) {
                  notify::error("Aurora", tr("settings.schema.system.presets.error"), r.message);
                  return;
                }
                notify::info("Aurora", tr("settings.schema.system.presets.imported"), r.message);
                (void)process::runAsync({"aurora-shell", "msg", "config-reload"});
              });
            },
            .glyph = "folder_open",
        },
        "preset import", true
    ));

    const auto addPresetEntries = [&entries, &configDir](const std::vector<aurora::config::PresetEntry>& list,
                                                              std::string_view source) {
      for (const auto& preset : list) {
        const auto display = preset.metadata.name.empty() ? preset.name : preset.metadata.name;
        const auto description = preset.metadata.description.empty()
            ? tr("settings.schema.system.presets.apply.description")
            : preset.metadata.description;
        const auto key = std::string(source) + ":" + preset.name;
        entries.push_back(makeEntry(
            SettingsSection::System, "presets", display, description,
            {"_runtime", "preset", "preview", key},
            ButtonSetting{
                .label = tr("settings.schema.system.presets.preview"),
                .action = [configDir, path = preset.path, display] {
                  aurora::config::PresetPreview preview;
                  auto r = aurora::config::PresetManager::previewPreset(configDir, path, preview);
                  if (!r.ok) {
                    notify::error("Aurora", tr("settings.schema.system.presets.error"), r.message);
                    return;
                  }
                  std::string body = tr("settings.schema.system.presets.preview.version") + " "
                      + preview.metadata.version + " · " + tr("settings.schema.system.presets.preview.schema") + " "
                      + std::to_string(preview.schemaVersion);
                  body += "\n" + tr("settings.schema.system.presets.preview.sections") + ": ";
                  for (std::size_t i = 0; i < preview.sections.size(); ++i) {
                    if (i > 0) body += ", ";
                    body += preview.sections[i];
                  }
                  notify::info("Aurora", tr("settings.schema.system.presets.preview.title", "name", display), body);
                },
                .glyph = "visibility",
            },
            "preset preview " + key, true
        ));
        entries.push_back(makeEntry(
            SettingsSection::System, "presets", display, description,
            {"_runtime", "preset", "apply", key},
            ButtonSetting{
                .label = tr("settings.schema.system.presets.apply"),
                .action = [configDir, name = preset.name] {
                  auto r = aurora::config::PresetManager::applyPreset(configDir, name);
                  if (!r.ok) notify::error("Aurora", tr("settings.schema.system.presets.error"), r.message);
                  else { notify::info("Aurora", tr("settings.schema.system.presets.applied"), name); (void)process::runAsync({"aurora-shell","msg","config-reload"}); }
                },
                .glyph = "palette",
            },
            "preset apply " + key, true
        ));
      }
    };
    addPresetEntries(aurora::config::PresetManager::listBundledPresets(), "bundled");
    addPresetEntries(aurora::config::PresetManager::listLibraryPresets(configDir), "library");

    entries.push_back(makeEntry(
        SettingsSection::System, "presets", tr("settings.schema.system.presets.backup.label"),
        tr("settings.schema.system.presets.backup.description"), {"_runtime", "preset", "backup"},
        ButtonSetting{
            .label = tr("settings.schema.system.presets.backup"),
            .action = [configDir, backupsDir, stateDir] {
              auto r = aurora::config::PresetManager::backupConfig(configDir, backupsDir / "manual", stateDir);
              if (!r.ok) notify::error("Aurora", tr("settings.schema.system.presets.error"), r.message);
              else notify::info("Aurora", tr("settings.schema.system.presets.backup_done"), r.message);
            },
            .glyph = "archive",
        },
        "backup config restore", true
    ));

    entries.push_back(makeEntry(
        SettingsSection::System, "presets", tr("settings.schema.system.presets.restore.label"),
        tr("settings.schema.system.presets.restore.description"), {"_runtime", "preset", "restore"},
        ButtonSetting{
            .label = tr("settings.schema.system.presets.restore"),
            .action = [configDir, backupsDir, stateDir, openDialog = env.openRestoreDialog] {
              if (openDialog) {
                openDialog();
                return;
              }
              auto r = aurora::config::PresetManager::restoreBackup(configDir, backupsDir / "manual", stateDir);
              if (!r.ok) notify::error("Aurora", tr("settings.schema.system.presets.error"), r.message);
              else { notify::info("Aurora", tr("settings.schema.system.presets.restored"), r.message); (void)process::runAsync({"aurora-shell","msg","config-reload"}); }
            },
            .glyph = "restore",
            .variant = ButtonVariant::Destructive,
        },
        "restore backup config", true
    ));
  }

} // namespace settings::registry
