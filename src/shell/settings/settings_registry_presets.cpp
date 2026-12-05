#include "config/preset_manager.h"
#include "i18n/i18n.h"
#include "notification/notifications.h"
#include "shell/settings/settings_registry.h"
#include "shell/settings/settings_registry_common.h"
#include "system/process.h"

namespace settings::registry {

  void addPresetSettings(std::vector<SettingEntry>& entries, const Config&, const RegistryEnvironment& env) {
    using i18n::tr;
    const auto configDir = env.configDirPath;
    const auto backupsDir = configDir / "backups";
    const auto stateDir = env.stateDirPath;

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
