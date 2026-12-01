#include "scripting/luau_host.h"
#include "scripting/script_api_context.h"
#include "system/desktop_entry.h"
#include "tests/test_check.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <string_view>
#include <unistd.h>

namespace fs = std::filesystem;

namespace {

  void writeDesktopEntry(
      const fs::path& dir, std::string_view id, std::string_view name, std::string_view icon, std::string_view wmClass
  ) {
    std::ofstream(dir / (std::string(id) + ".desktop"))
        << "[Desktop Entry]\n"
        << "Type=Application\n"
        << "Name="
        << name
        << "\n"
        << "Exec="
        << id
        << "\n"
        << "Icon="
        << icon
        << "\n"
        << "StartupWMClass="
        << wmClass
        << "\n";
  }

} // namespace

int main() {
  char tempDir[] = "/tmp/aurora-shell-app-icon-path-test-XXXXXX";
  if (mkdtemp(tempDir) == nullptr) {
    std::perror("mkdtemp");
    return 1;
  }
  const fs::path root(tempDir);
  const fs::path data = root / "data";
  const fs::path applications = data / "applications";
  const fs::path pixmaps = data / "pixmaps";
  fs::create_directories(applications);
  fs::create_directories(pixmaps);

  // Shaped like com.microsoft.VSCode / com.microsoft.VSCodeInsiders (issue #5250), with made-up names
  // because the scan always appends /usr/share and host entries or themed icons must not interfere.
  writeDesktopEntry(
      applications, "org.example.AuroraSample", "Aurora Sample", "aurorasample", "org.example.AuroraSample"
  );
  writeDesktopEntry(
      applications, "org.example.AuroraSampleInsiders", "Aurora Sample - Insiders", "aurorasample-insiders",
      "org.example.AuroraSampleInsiders"
  );
  writeDesktopEntry(applications, "org.example.aurorawrapped", "Wrapped Sample", "org.example.aurorawrapped", "");
  for (const char* icon : {"aurorasample.png", "aurorasample-insiders.png", "org.example.aurorawrapped.png"}) {
    std::ofstream(pixmaps / icon) << "png";
  }

  setenv("HOME", tempDir, 1);
  setenv("XDG_DATA_HOME", (root / "empty").c_str(), 1);
  setenv("XDG_DATA_DIRS", data.c_str(), 1);
  // Populates the snapshot the binding reads.
  TEST_CHECK(
      std::ranges::count_if(
          desktopEntries(), [](const DesktopEntry& entry) { return entry.id.starts_with("org.example."); }
      )
      == 3
  );

  scripting::ScriptApiContext api;
  LuauHost host(api, "test/plugin:service");
  const std::string px = pixmaps.string() + "/";
  TEST_CHECK(host.exec(
      "=app-icon-path",
      std::format(
          R"(
    local px = "{}"
    -- Raw icon name: must not be token-matched to org.example.AuroraSample.
    assert(aurora.appIconPath("aurorasample-insiders") == px .. "aurorasample-insiders.png")
    -- Absolute paths are returned as-is when they exist, nil otherwise.
    assert(aurora.appIconPath(px .. "aurorasample-insiders.png") == px .. "aurorasample-insiders.png")
    assert(aurora.appIconPath(px .. "missing-aurorasample.png") == nil)
    -- Exact desktop-entry ids and raw names keep working.
    assert(aurora.appIconPath("org.example.AuroraSampleInsiders") == px .. "aurorasample-insiders.png")
    assert(aurora.appIconPath("aurorasample") == px .. "aurorasample.png")
    -- Window app ids still reach the taskbar heuristics (#4571).
    assert(aurora.appIconPath(".aurorawrapped-gui-wrapped") == px .. "org.example.aurorawrapped.png")
    -- No bare "aurora" token: an installed dev.agrstudio.AuroraShell entry would token-match it.
    assert(aurora.appIconPath("auroramissing-app") == nil)
  )",
          px
      )
  ));

  std::error_code ec;
  fs::remove_all(root, ec);
  return 0;
}
