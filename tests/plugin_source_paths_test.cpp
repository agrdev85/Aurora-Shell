#include "config/config_types.h"
#include "scripting/plugin_source_paths.h"
#include "tests/test_check.h"

#include <cstdlib>
#include <filesystem>
#include <string>

int main() {
  ::setenv("AURORA_STATE_HOME", "/tmp/aurora-shell-path-test-state", 1);
  ::setenv("AURORA_DATA_HOME", "/tmp/aurora-shell-path-test-data", 1);

  const PluginSourceConfig gitSource{
      .kind = PluginSourceKind::Git,
      .name = "official",
      .location = "https://example.invalid/plugins.git",
  };
  const PluginSourceConfig pathSource{
      .kind = PluginSourceKind::Path,
      .name = "dev",
      .location = "~/dev/aurora-shell-plugins",
  };

  const std::filesystem::path stateRoot = "/tmp/aurora-shell-path-test-state/aurora";
  TEST_CHECK(
      scripting::plugin_paths::localSourceRoot()
      == std::filesystem::path("/tmp/aurora-shell-path-test-data/aurora/plugins")
  );
  TEST_CHECK(scripting::plugin_paths::sourceStorageRoot(gitSource) == stateRoot / "plugins/sources/official");
  TEST_CHECK(scripting::plugin_paths::gitRepoRoot(gitSource) == stateRoot / "plugins/sources/official/repo");
  TEST_CHECK(scripting::plugin_paths::gitMaterializedRoot(gitSource) == stateRoot / "plugins/materialized/official");
  TEST_CHECK(scripting::plugin_paths::registryRoot(gitSource) == stateRoot / "plugins/materialized/official");
  TEST_CHECK(isDefaultPluginSourceName("official"));
  TEST_CHECK(isDefaultPluginSourceName("community"));
  TEST_CHECK(!isDefaultPluginSourceName("dev"));
  // Path source registry root expands the user path
  TEST_CHECK(scripting::plugin_paths::registryRoot(pathSource).string().ends_with("/dev/aurora-plugins"));
  TEST_CHECK(scripting::plugin_paths::pathIsInside("/tmp/aurora-shell/a/b", "/tmp/aurora"));
  // Parent path must not count as inside itself
  TEST_CHECK(!scripting::plugin_paths::pathIsInside("/tmp/aurora", "/tmp/aurora"));
  // Sibling prefix must not count as inside parent
  TEST_CHECK(!scripting::plugin_paths::pathIsInside("/tmp/aurora-shell-other/a", "/tmp/aurora"));

  return 0;
}
