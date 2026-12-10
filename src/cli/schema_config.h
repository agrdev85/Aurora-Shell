#pragma once

#include "cli/schema.h"

#include <array>
#include <string_view>

namespace aurora::cli {

  inline constexpr std::array kConfigValidatePositionals{
      Positional{"path", "Config file or directory; defaults to the active config", {}, false, false, false},
  };
  inline constexpr Command kConfigValidateCmd{
      "validate",
      "Check config validity",
      "With no path, validates the merged configuration the way the shell loads it:\n"
      "  - every *.toml in the active config dir, then\n"
      "  - the state-dir settings.toml overrides.\n\n"
      "With a directory path, validates only that directory's *.toml files.\n"
      "With a file path, validates only that file.\n\n"
      "Reports TOML syntax errors, unknown sections/settings, and bad values\n"
      "(wrong type, out-of-range, invalid enum/color). Exits 1 if any error is found.",
      {},
      {},
      kConfigValidatePositionals,
      {},
      false,
  };

  inline constexpr std::array<std::string_view, 2> kConfigExportModeChoices{"merged", "full"};
  inline constexpr std::array<std::string_view, 3> kConfigExportCredentialChoices{"keep", "omit", "blank"};
  inline constexpr std::array kConfigExportFlags{
      Flag{
          "--credentials",
          {},
          "<mode>",
          "keep, omit, or blank credential values",
          kConfigExportCredentialChoices,
          "keep",
          false,
          false
      },
  };
  inline constexpr std::array kConfigExportPositionals{
      Positional{"mode", "Export mode (default: merged)", kConfigExportModeChoices, false, false, false},
  };
  inline constexpr Command kConfigExportCmd{
      "export",
      "Print the active config as TOML",
      "Prints TOML to stdout from the same config stack used by the shell:\n"
      "  - every *.toml in the active config dir, then\n"
      "  - the optional .aurora-preset defaults layer, then\n"
      "  - the state-dir settings.toml overrides.\n\n"
      "Modes:\n"
      "  merged  Export merged user config only (default)\n"
      "  full    Export full effective config, including built-in defaults\n\n"
      "--credentials controls values that can hold credentials: calendar account\n"
      "server_url, git plugin source location, and plugin settings marked secret.\n"
      "  keep   Print them as configured (default)\n"
      "  omit   Leave the keys out\n"
      "  blank  Keep the keys with empty values",
      {},
      kConfigExportFlags,
      kConfigExportPositionals,
      {},
      false,
  };

  inline constexpr std::array kConfigExportPresetFlags{
      Flag{"--output", {}, "<file>", "Output .aurora-preset file", {}, {}, true, true},
      Flag{"--mode", {}, "<mode>", "Export mode", kConfigExportModeChoices, {}, false, true},
      Flag{
          "--credentials",
          {},
          "<mode>",
          "How to export credential-like values",
          kConfigExportCredentialChoices,
          {},
          false,
          true,
      },
      Flag{"--section", {}, "<key>", "Only export this root section (repeatable)", {}, {}, true, false},
      Flag{"--sign", {}, "", "Sign the exported preset with the local key", {}, {}, false, false},
      Flag{"--bundle", {}, "", "Export as a preset bundle directory", {}, {}, false, false},
  };
  inline constexpr Command kConfigExportPresetCmd{
      "export-preset",
      "Export the active config as an .aurora-preset file or bundle directory",
      {},
      {},
      kConfigExportPresetFlags,
      {},
      {},
      false,
  };

  inline constexpr std::array kConfigImportPresetPositionals{
      Positional{"file", "Preset TOML file or bundle directory to import", {}, true, false, false},
  };
  inline constexpr Command kConfigImportPresetCmd{
      "import-preset",
      "Import a preset as .aurora-preset defaults",
      {},
      {},
      {},
      kConfigImportPresetPositionals,
      {},
      false,
  };

  inline constexpr std::array kConfigApplyPresetPositionals{
      Positional{"name", "Bundled preset name", {}, true, false, false},
  };
  inline constexpr Command kConfigApplyPresetCmd{
      "apply-preset",
      "Apply a bundled visual preset",
      {},
      {},
      {},
      kConfigApplyPresetPositionals,
      {},
      false,
  };

  inline constexpr Command kConfigResetPresetCmd{
      "reset-preset",
      "Remove the active .aurora-preset file",
      {},
      {},
      {},
      {},
      {},
      false,
  };

  inline constexpr Command kConfigListPresetsCmd{
      "list-presets",
      "List bundled and library presets",
      {},
      {},
      {},
      {},
      {},
      false,
  };

  inline constexpr std::array kConfigSavePresetPositionals{
      Positional{"file", "Preset TOML file", {}, true, false, false},
      Positional{"name", "Library preset name", {}, true, false, false},
  };
  inline constexpr Command kConfigSavePresetCmd{
      "save-preset",
      "Save a preset file to the local preset library",
      {},
      {},
      {},
      kConfigSavePresetPositionals,
      {},
      false,
  };

  inline constexpr std::array kConfigBackupPresetPositionals{
      Positional{"dir", "Backup directory", {}, true, false, false},
  };
  inline constexpr Command kConfigBackupPresetCmd{
      "backup-config",
      "Backup config directory toml/json files",
      {},
      {},
      {},
      kConfigBackupPresetPositionals,
      {},
      false,
  };
  inline constexpr Command kConfigRestorePresetCmd{
      "restore-config",
      "Restore config directory from backup",
      {},
      {},
      {},
      kConfigBackupPresetPositionals,
      {},
      false,
  };

  inline constexpr Command kConfigSettingsCountCmd{
      "settings-count",
      "Count Settings UI controls",
      "Counts one Settings UI row/control per SettingEntry: toggles, sliders, lists,\n"
      "and pickers. Dropdown options and SettingsWindow-only action buttons are not\n"
      "counted separately.",
      {},
      {},
      {},
      {},
      false,
  };

  inline constexpr std::array kConfigReplayFlags{
      Flag{"--target", {}, "<dir>", "Directory where replay files are written", {}, {}, false, true},
      Flag{"--flattened", {}, {}, "Write only merged_config.content as config.toml", {}, {}, false, false},
      Flag{"--force", {}, {}, "Remove an existing target directory before writing", {}, {}, false, false},
  };
  inline constexpr std::array kConfigReplayPositionals{
      Positional{"report.toml", "Support report to replay", {}, true, false, false},
  };
  inline constexpr Command kConfigReplayReportCmd{
      "replay-report",
      "Reconstruct config and state from a support report",
      "Reconstruct config-home/aurora-shell and state-home/aurora-shell from a support report.\n\n"
      "With --flattened, reconstruct a single config-home/aurora-shell/config.toml from the report's merged config.",
      {},
      kConfigReplayFlags,
      kConfigReplayPositionals,
      {},
      false,
  };

  inline constexpr Command kConfigPresetPreviewCmd{
      "preview-preset",
      "Validate and preview a preset without applying it",
      {},
      {},
      {},
      kConfigImportPresetPositionals,
      {},
      false,
  };
  inline constexpr Command kConfigPresetKeygenCmd{
      "preset-keygen",
      "Generate a preset signing keypair and trust the public key",
      {},
      {},
      {},
      {},
      {},
      false,
  };
  inline constexpr std::array kConfigPresetFilePositionals{
      Positional{"file", "Preset TOML file", {}, true, false, false},
  };
  inline constexpr Command kConfigPresetSignCmd{
      "preset-sign",
      "Sign a preset file",
      {},
      {},
      {},
      kConfigPresetFilePositionals,
      {},
      false,
  };
  inline constexpr Command kConfigPresetVerifyCmd{
      "preset-verify",
      "Verify a preset checksum and signature",
      {},
      {},
      {},
      kConfigPresetFilePositionals,
      {},
      false,
  };
  inline constexpr std::array kConfigPresetTrustPositionals{
      Positional{"public-key", "Ed25519 public key in hex", {}, true, false, false},
  };
  inline constexpr Command kConfigPresetTrustAddCmd{
      "preset-trust-add",
      "Trust a preset signing key",
      {},
      {},
      {},
      kConfigPresetTrustPositionals,
      {},
      false,
  };
  inline constexpr Command kConfigPresetTrustRemoveCmd{
      "preset-trust-remove",
      "Remove a trusted preset signing key",
      {},
      {},
      {},
      kConfigPresetTrustPositionals,
      {},
      false,
  };
  inline constexpr Command kConfigPresetTrustListCmd{
      "preset-trust-list",
      "List trusted preset signing keys",
      {},
      {},
      {},
      {},
      {},
      false,
  };

  inline constexpr Command kConfigListLockscreenLooksCmd{
      "list-lockscreen-looks",
      "List bundled and user lock screen looks",
      "Lists built-in lock screen looks from the application assets and user looks from\n"
      "the config directory. User looks override a built-in look with the same id.",
      {},
      {},
      {},
      {},
      false,
  };
  inline constexpr std::array kConfigApplyLockscreenLookPositionals{
      Positional{"id", "Lock screen look id", {}, true, false, false},
  };
  inline constexpr Command kConfigApplyLockscreenLookCmd{
      "apply-lockscreen-look",
      "Apply a lock screen look",
      "Applies the look's visual lock screen settings and replaces [lockscreen_widgets]\n"
      "with the look snapshot. Security settings and other lock screen options are kept.",
      {},
      {},
      kConfigApplyLockscreenLookPositionals,
      {},
      false,
  };
  inline constexpr Command kConfigCurrentLockscreenLookCmd{
      "current-lockscreen-look",
      "Print the active lock screen look id",
      {},
      {},
      {},
      {},
      {},
      false,
  };
  inline constexpr Command kConfigResetLockscreenLookCmd{
      "reset-lockscreen-look",
      "Clear the active lock screen look label",
      "Removes the look label without changing the current lock screen appearance.",
      {},
      {},
      {},
      {},
      false,
  };
  inline constexpr std::array kConfigSaveLockscreenLookPositionals{
      Positional{"name", "Lock screen look name", {}, true, false, false},
  };
  inline constexpr Command kConfigSaveLockscreenLookCmd{
      "save-lockscreen-look",
      "Save the current lock screen as a user look",
      "Captures the current lock screen visual settings, wallpaper and widget layout into\n"
      "a user look under the config directory, then activates it.",
      {},
      {},
      kConfigSaveLockscreenLookPositionals,
      {},
      false,
  };
  inline constexpr std::array kConfigExportLockscreenLookPositionals{
      Positional{"id", "Lock screen look id", {}, true, false, false},
      Positional{"output", "Output .aurora-look archive", {}, true, false, false},
  };
  inline constexpr Command kConfigExportLockscreenLookCmd{
      "export-lockscreen-look",
      "Export a lock screen look",
      "Writes the look bundle to a .aurora-look archive.",
      {},
      {},
      kConfigExportLockscreenLookPositionals,
      {},
      false,
  };
  inline constexpr std::array kConfigImportLockscreenLookPositionals{
      Positional{"file", "Look archive to import", {}, true, false, false},
  };
  inline constexpr Command kConfigImportLockscreenLookCmd{
      "import-lockscreen-look",
      "Import a lock screen look",
      "Extracts a .aurora-look archive into the user look library. An existing user look\n"
      "with the same id is replaced.",
      {},
      {},
      kConfigImportLockscreenLookPositionals,
      {},
      false,
  };
  inline constexpr std::array kConfigDeleteLockscreenLookPositionals{
      Positional{"id", "Lock screen look id", {}, true, false, false},
  };
  inline constexpr Command kConfigDeleteLockscreenLookCmd{
      "delete-lockscreen-look",
      "Delete a user lock screen look",
      "Removes a user look from the config directory. Bundled looks cannot be deleted.",
      {},
      {},
      kConfigDeleteLockscreenLookPositionals,
      {},
      false,
  };

  inline constexpr std::array kConfigSubcommands{
      kConfigExportCmd,
      kConfigExportPresetCmd,
      kConfigImportPresetCmd,
      kConfigApplyPresetCmd,
      kConfigResetPresetCmd,
      kConfigListPresetsCmd,
      kConfigListLockscreenLooksCmd,
      kConfigApplyLockscreenLookCmd,
      kConfigCurrentLockscreenLookCmd,
      kConfigResetLockscreenLookCmd,
      kConfigSaveLockscreenLookCmd,
      kConfigExportLockscreenLookCmd,
      kConfigImportLockscreenLookCmd,
      kConfigDeleteLockscreenLookCmd,
      kConfigSavePresetCmd,
      kConfigBackupPresetCmd,
      kConfigRestorePresetCmd,
      kConfigPresetPreviewCmd,
      kConfigPresetKeygenCmd,
      kConfigPresetSignCmd,
      kConfigPresetVerifyCmd,
      kConfigPresetTrustAddCmd,
      kConfigPresetTrustRemoveCmd,
      kConfigPresetTrustListCmd,
      kConfigReplayReportCmd,
      kConfigSettingsCountCmd,
      kConfigValidateCmd,
  };
  inline constexpr Command kConfigCmd{
      "config", "Validate config and support/replay helpers", {}, {}, {}, {}, kConfigSubcommands, false,
  };

} // namespace aurora::cli
