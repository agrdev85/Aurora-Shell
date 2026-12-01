#include "config/preset_migrations.h"

#include <algorithm>
#include <array>

namespace aurora::config {
  namespace {

    void migrateToStringSchemaVersion(toml::table& root, schema::Diagnostics& diag) {
      auto* preset = root["aurora_preset"].as_table();
      if (preset == nullptr) return;
      const auto node = (*preset)["schema_version"];
      if (!node.is_string()) return;
      const auto value = node.value_or<std::string>("");
      if (value.empty() || !std::ranges::all_of(value, [](unsigned char c) { return c >= '0' && c <= '9'; })) {
        diag.warn("aurora_preset.schema_version", "non-numeric schema version left unchanged", "preset.migration");
        return;
      }
      try {
        const int version = std::stoi(value);
        preset->insert_or_assign("schema_version", static_cast<std::int64_t>(version));
        diag.warn("aurora_preset.schema_version", "normalized string schema version to integer", "preset.migration");
      } catch (const std::exception&) {
        diag.warn("aurora_preset.schema_version", "schema version out of range", "preset.migration");
      }
    }

  } // namespace

  const std::vector<PresetMigration>& presetMigrations() {
    static const std::vector<PresetMigration> migrations{
        {2, "normalize string schema_version to integer", migrateToStringSchemaVersion},
    };
    return migrations;
  }

  int currentPresetSchemaVersion() {
    const auto& migrations = presetMigrations();
    return migrations.empty() ? 1 : migrations.back().toVersion;
  }

  int storedPresetSchemaVersion(const toml::table& root, schema::Diagnostics& diag) {
    const auto* preset = root["aurora_preset"].as_table();
    if (preset == nullptr) return 1;
    const auto node = (*preset)["schema_version"];
    if (!node) return 1;
    if (const auto value = node.value<std::int64_t>()) {
      if (*value < 1) {
        diag.error("aurora_preset.schema_version", "schema version must be positive", "preset.version.invalid");
        return 1;
      }
      if (*value > currentPresetSchemaVersion()) {
        diag.error(
            "aurora_preset.schema_version", "preset schema version is newer than supported",
            "preset.version.unsupported"
        );
        return currentPresetSchemaVersion();
      }
      return static_cast<int>(*value);
    }
    if (node.is_string()) return 1;
    diag.error("aurora_preset.schema_version", "schema version must be an integer", "preset.version.invalid");
    return 1;
  }

  int applyPendingPresetMigrations(toml::table& root, int storedVersion, schema::Diagnostics& diag) {
    int version = std::clamp(storedVersion, 1, currentPresetSchemaVersion());
    for (const auto& migration : presetMigrations()) {
      if (migration.toVersion <= version) continue;
      migration.apply(root, diag);
      if (auto* preset = root["aurora_preset"].as_table(); preset != nullptr) {
        preset->insert_or_assign("schema_version", static_cast<std::int64_t>(migration.toVersion));
      }
      version = migration.toVersion;
      diag.warn(
          "aurora_preset.schema_version", std::string("migrated to schema version ") + std::to_string(version),
          "preset.migration"
      );
    }
    return version;
  }

} // namespace aurora::config
