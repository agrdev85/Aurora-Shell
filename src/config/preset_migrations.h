#pragma once

#include "config/schema/diagnostics.h"

#include <string>
#include <string_view>
#include <vector>

#include <toml++/toml.h>

namespace aurora::config {

  struct PresetMigration {
    int toVersion;
    std::string_view summary;
    void (*apply)(toml::table& root, schema::Diagnostics& diag);
  };

  const std::vector<PresetMigration>& presetMigrations();
  int currentPresetSchemaVersion();
  int storedPresetSchemaVersion(const toml::table& root, schema::Diagnostics& diag);
  int applyPendingPresetMigrations(toml::table& root, int storedVersion, schema::Diagnostics& diag);

} // namespace aurora::config
