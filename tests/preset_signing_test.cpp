#include "config/preset_manager.h"
#include "security/preset_signing.h"
#include "tests/test_check.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <unistd.h>

#include <toml++/toml.h>

namespace {

  class TempDir {
  public:
    TempDir() : m_path(std::filesystem::temp_directory_path() / ("preset-signing-" + std::to_string(::getpid()))) {
      std::filesystem::remove_all(m_path);
      std::filesystem::create_directories(m_path);
    }
    ~TempDir() { std::filesystem::remove_all(m_path); }
    [[nodiscard]] const std::filesystem::path& path() const { return m_path; }

  private:
    std::filesystem::path m_path;
  };

  void writeFile(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::trunc);
    out << content;
  }

  void checkKeySignVerify() {
    aurora::security::PresetSigningKey key;
    std::string error;
    TEST_CHECK(aurora::security::generatePresetSigningKey(key, error));
    TEST_CHECK(key.secretHex.size() == 128);
    TEST_CHECK(key.publicHex.size() == 64);
    const auto payload = aurora::security::presetSigningPayload("id", "name", "1.0.0", 2, "abc", "body");
    const auto signature = aurora::security::signPresetPayload(key, payload, error);
    TEST_CHECK(error.empty());
    TEST_CHECK(signature.size() == 128);
    TEST_CHECK(aurora::security::verifyPresetSignature(key.publicHex, signature, payload, error));
    TEST_CHECK(error.empty());
    TEST_CHECK(!aurora::security::verifyPresetSignature(key.publicHex, signature, payload + "x", error));
    TEST_CHECK(!aurora::security::verifyPresetSignature(std::string(64, 'z'), signature, payload, error));
  }

  void checkTrustModeParsing() {
    aurora::security::PresetTrustMode mode;
    TEST_CHECK(aurora::security::parsePresetTrustMode("off", mode));
    TEST_CHECK(mode == aurora::security::PresetTrustMode::Off);
    TEST_CHECK(aurora::security::parsePresetTrustMode("require", mode));
    TEST_CHECK(mode == aurora::security::PresetTrustMode::Require);
    TEST_CHECK(!aurora::security::parsePresetTrustMode("bogus", mode));
    TEST_CHECK(std::string(aurora::security::presetTrustModeName(mode)) == "require");
  }

  void checkPresetSignRoundtrip() {
    const TempDir dir;
    const auto preset = dir.path() / "preset.toml";
    writeFile(preset, R"(
[aurora_preset]
id = "demo"
name = "Demo"
version = "1.0.0"

[theme]
source = "builtin"
)");
    auto keygen = aurora::config::PresetManager::presetKeygen(dir.path());
    TEST_CHECK(keygen.ok);
    auto signResult = aurora::config::PresetManager::presetSignFile(dir.path(), preset);
    TEST_CHECK(signResult.ok);
    auto verified = aurora::config::PresetManager::presetVerifyFile(dir.path(), preset);
    TEST_CHECK(verified.ok);
    TEST_CHECK(verified.warnings.empty());

    auto table = toml::parse_file(preset.string());
    auto* metadata = table["aurora_preset"].as_table();
    TEST_CHECK(metadata != nullptr);
    TEST_CHECK(metadata->contains("sha256"));
    metadata->insert_or_assign("sha256", std::string(64, '0'));
    std::ostringstream tamperedContent;
    tamperedContent << table;
    writeFile(preset, tamperedContent.str());
    auto tampered = aurora::config::PresetManager::presetVerifyFile(dir.path(), preset);
    TEST_CHECK(!tampered.ok);
    TEST_CHECK(tampered.message == "preset checksum mismatch");
  }

  void checkPreview() {
    const TempDir dir;
    const auto preset = dir.path() / "preset.toml";
    writeFile(preset, R"(
[aurora_preset]
id = "preview"
name = "Preview"
version = "2.0.0"

[theme]
source = "builtin"

[bar]
enabled = true
)");
    aurora::config::PresetPreview preview;
    auto result = aurora::config::PresetManager::previewPreset(dir.path(), preset, preview);
    TEST_CHECK(result.ok);
    TEST_CHECK(preview.metadata.name == "Preview");
    TEST_CHECK(preview.sections.size() == 2);
    TEST_CHECK(preview.sections[0] == "bar");
    TEST_CHECK(preview.sections[1] == "theme");
    TEST_CHECK(preview.schemaVersion == 1);
    TEST_CHECK(preview.needsMigration);
  }

} // namespace

int main() {
  checkKeySignVerify();
  checkTrustModeParsing();
  checkPresetSignRoundtrip();
  checkPreview();
  return 0;
}
