#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace aurora::security {

  enum class PresetTrust : std::uint8_t {
    Disabled,
    Unsigned,
    Untrusted,
    Invalid,
    Valid,
  };

  enum class PresetTrustMode : std::uint8_t {
    Off,
    Warn,
    Require,
  };

  struct PresetSigningKey {
    std::string secretHex;
    std::string publicHex;
  };

  struct PresetSignatureInfo {
    std::string algorithm;
    std::string signer;
    std::string signature;
  };

  std::string presetSigningPayload(
      std::string_view id, std::string_view name, std::string_view version, std::int64_t schemaVersion,
      std::string_view sha256, std::string_view canonicalBody
  );

  bool generatePresetSigningKey(PresetSigningKey& key, std::string& error);
  std::string signPresetPayload(const PresetSigningKey& key, std::string_view payload, std::string& error);
  bool verifyPresetSignature(
      std::string_view signerHex, std::string_view signatureHex, std::string_view payload, std::string& error
  );

  std::filesystem::path presetSigningKeyPath(const std::filesystem::path& configDir);
  std::filesystem::path presetSigningPolicyPath(const std::filesystem::path& configDir);

  PresetSigningKey loadOrCreatePresetSigningKey(const std::filesystem::path& configDir, std::string& error);
  PresetTrustMode presetTrustMode(const std::filesystem::path& configDir);
  std::vector<std::string> loadTrustedPresetKeys(const std::filesystem::path& configDir);
  bool addTrustedPresetKey(const std::filesystem::path& configDir, std::string_view publicHex, std::string& error);
  bool removeTrustedPresetKey(const std::filesystem::path& configDir, std::string_view publicHex, std::string& error);

  const char* presetTrustName(PresetTrust trust);
  const char* presetTrustModeName(PresetTrustMode mode);
  bool parsePresetTrustMode(std::string_view name, PresetTrustMode& mode);

} // namespace aurora::security
