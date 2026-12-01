#include "config/preset_migrations.h"
#include "tests/test_check.h"

#include <toml++/toml.h>

namespace {

  void checkCurrentVersion() {
    TEST_CHECK(aurora::config::currentPresetSchemaVersion() == 2);
    TEST_CHECK(aurora::config::presetMigrations().size() == 1);
  }

  void checkStoredVersion() {
    aurora::config::schema::Diagnostics diag;
    toml::table root;
    TEST_CHECK(aurora::config::storedPresetSchemaVersion(root, diag) == 1);
    TEST_CHECK(!diag.hasErrors());

    toml::table preset;
    preset.insert_or_assign("schema_version", std::int64_t{2});
    root.insert_or_assign("aurora_preset", preset);
    TEST_CHECK(aurora::config::storedPresetSchemaVersion(root, diag) == 2);
    TEST_CHECK(!diag.hasErrors());

    root.clear();
    toml::table future;
    future.insert_or_assign("schema_version", std::int64_t{99});
    root.insert_or_assign("aurora_preset", future);
    TEST_CHECK(aurora::config::storedPresetSchemaVersion(root, diag) == 2);
    TEST_CHECK(diag.hasErrors());
  }

  void checkStringVersionMigration() {
    aurora::config::schema::Diagnostics diag;
    toml::table preset;
    preset.insert_or_assign("schema_version", std::string("1"));
    toml::table root;
    root.insert_or_assign("aurora_preset", preset);
    const int applied = aurora::config::applyPendingPresetMigrations(root, 1, diag);
    TEST_CHECK(applied == 2);
    TEST_CHECK(!diag.hasErrors());
    const auto* table = root["aurora_preset"].as_table();
    TEST_CHECK(table != nullptr);
    TEST_CHECK(table->at("schema_version").value<std::int64_t>() == 2);
  }

} // namespace

int main() {
  checkCurrentVersion();
  checkStoredVersion();
  checkStringVersionMigration();
  return 0;
}
