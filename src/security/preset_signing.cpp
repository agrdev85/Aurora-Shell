#include "security/preset_signing.h"

#include "config/atomic_file.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <fstream>
#include <sstream>
#include <sodium.h>

#include <toml++/toml.h>

namespace aurora::security {
  namespace {

    constexpr std::string_view kPayloadPrefix = "aurora-preset-v1";

    std::string appendField(std::string out, std::string_view value) {
      out.append(std::to_string(value.size()));
      out.push_back(':');
      out.append(value);
      out.push_back('\n');
      return out;
    }

    std::string hexEncode(const unsigned char* data, std::size_t size) {
      std::string out(size * 2, '\0');
      sodium_bin2hex(out.data(), out.size() + 1, data, size);
      return out;
    }

    bool hexDecode(std::string_view hex, unsigned char* out, std::size_t outSize) {
      if (hex.size() != outSize * 2) return false;
      std::size_t parsed = 0;
      return sodium_hex2bin(out, outSize, hex.data(), hex.size(), nullptr, &parsed, nullptr) == 0 && parsed == outSize;
    }

    std::string readSmallFile(const std::filesystem::path& path, std::string& error) {
      std::ifstream in(path, std::ios::binary);
      if (!in.is_open()) {
        error = std::format("failed to open '{}'", path.string());
        return {};
      }
      std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      if (content.size() > 64 * 1024) {
        error = "signing file too large";
        return {};
      }
      return content;
    }

  } // namespace

  std::string presetSigningPayload(
      std::string_view id, std::string_view name, std::string_view version, std::int64_t schemaVersion,
      std::string_view sha256, std::string_view canonicalBody
  ) {
    std::string out(kPayloadPrefix);
    out.push_back('\n');
    out = appendField(std::move(out), id);
    out = appendField(std::move(out), name);
    out = appendField(std::move(out), version);
    out = appendField(std::move(out), std::to_string(schemaVersion));
    out = appendField(std::move(out), sha256);
    out.append(canonicalBody);
    return out;
  }

  bool generatePresetSigningKey(PresetSigningKey& key, std::string& error) {
    if (sodium_init() < 0) {
      error = "failed to initialize crypto library";
      return false;
    }
    std::array<unsigned char, crypto_sign_PUBLICKEYBYTES> publicKey{};
    std::array<unsigned char, crypto_sign_SECRETKEYBYTES> secretKey{};
    crypto_sign_keypair(publicKey.data(), secretKey.data());
    key.publicHex = hexEncode(publicKey.data(), publicKey.size());
    key.secretHex = hexEncode(secretKey.data(), secretKey.size());
    return true;
  }

  std::string signPresetPayload(const PresetSigningKey& key, std::string_view payload, std::string& error) {
    if (sodium_init() < 0) {
      error = "failed to initialize crypto library";
      return {};
    }
    std::array<unsigned char, crypto_sign_SECRETKEYBYTES> secretKey{};
    if (!hexDecode(key.secretHex, secretKey.data(), secretKey.size())) {
      error = "invalid signing key";
      return {};
    }
    std::array<unsigned char, crypto_sign_BYTES> signature{};
    crypto_sign_detached(
        signature.data(), nullptr, reinterpret_cast<const unsigned char*>(payload.data()), payload.size(),
        secretKey.data()
    );
    return hexEncode(signature.data(), signature.size());
  }

  bool verifyPresetSignature(
      std::string_view signerHex, std::string_view signatureHex, std::string_view payload, std::string& error
  ) {
    if (sodium_init() < 0) {
      error = "failed to initialize crypto library";
      return false;
    }
    std::array<unsigned char, crypto_sign_PUBLICKEYBYTES> publicKey{};
    std::array<unsigned char, crypto_sign_BYTES> signature{};
    if (!hexDecode(signerHex, publicKey.data(), publicKey.size())) {
      error = "invalid signer key";
      return false;
    }
    if (!hexDecode(signatureHex, signature.data(), signature.size())) {
      error = "invalid signature encoding";
      return false;
    }
    return crypto_sign_verify_detached(
               signature.data(), reinterpret_cast<const unsigned char*>(payload.data()), payload.size(), publicKey.data()
           )
           == 0;
  }

  std::filesystem::path presetSigningKeyPath(const std::filesystem::path& configDir) {
    return configDir / "presets" / "signing.key";
  }

  std::filesystem::path presetSigningPolicyPath(const std::filesystem::path& configDir) {
    return configDir / "presets" / "signing.toml";
  }

  PresetSigningKey loadOrCreatePresetSigningKey(const std::filesystem::path& configDir, std::string& error) {
    const auto path = presetSigningKeyPath(configDir);
    std::error_code ec;
    if (std::filesystem::is_regular_file(path, ec)) {
      const auto content = readSmallFile(path, error);
      if (!error.empty()) return {};
      std::vector<std::string> lines;
      std::istringstream stream(content);
      for (std::string line; std::getline(stream, line);) {
        if (!line.empty()) lines.push_back(line);
      }
      if (lines.size() < 2) {
        error = "invalid signing key file";
        return {};
      }
      return {.secretHex = lines[0], .publicHex = lines[1]};
    }
    PresetSigningKey key;
    if (!generatePresetSigningKey(key, error)) return {};
    std::filesystem::create_directories(path.parent_path(), ec);
    if (!writeTextFileAtomic(path, key.secretHex + "\n" + key.publicHex + "\n")) {
      error = "failed to write signing key";
      return {};
    }
    std::filesystem::permissions(path, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write, ec);
    return key;
  }

  PresetTrustMode presetTrustMode(const std::filesystem::path& configDir) {
    const auto path = presetSigningPolicyPath(configDir);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return PresetTrustMode::Warn;
    std::string error;
    const auto content = readSmallFile(path, error);
    if (!error.empty()) return PresetTrustMode::Warn;
    try {
      const auto table = toml::parse(content);
      const auto mode = table["mode"].value_or<std::string>("warn");
      PresetTrustMode parsed;
      return parsePresetTrustMode(mode, parsed) ? parsed : PresetTrustMode::Warn;
    } catch (const toml::parse_error&) {
      return PresetTrustMode::Warn;
    }
  }

  std::vector<std::string> loadTrustedPresetKeys(const std::filesystem::path& configDir) {
    const auto path = presetSigningPolicyPath(configDir);
    std::vector<std::string> keys;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return keys;
    std::string error;
    const auto content = readSmallFile(path, error);
    if (!error.empty()) return keys;
    try {
      const auto table = toml::parse(content);
      if (const auto* array = table["trusted_keys"].as_array()) {
        for (const auto& node : *array) {
          if (const auto value = node.value<std::string>(); value && !value->empty()) {
            keys.push_back(*value);
          }
        }
      }
    } catch (const toml::parse_error&) {
      return {};
    }
    return keys;
  }

  bool addTrustedPresetKey(const std::filesystem::path& configDir, std::string_view publicHex, std::string& error) {
    auto keys = loadTrustedPresetKeys(configDir);
    if (std::ranges::find(keys, publicHex) != keys.end()) return true;
    keys.emplace_back(publicHex);
    toml::table table;
    table.insert_or_assign("mode", std::string(presetTrustModeName(presetTrustMode(configDir))));
    toml::array array;
    for (const auto& key : keys) array.push_back(key);
    table.insert_or_assign("trusted_keys", std::move(array));
    std::ostringstream oss;
    oss << table;
    const auto path = presetSigningPolicyPath(configDir);
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (!writeTextFileAtomic(path, oss.str())) {
      error = "failed to write trust policy";
      return false;
    }
    return true;
  }

  bool removeTrustedPresetKey(const std::filesystem::path& configDir, std::string_view publicHex, std::string& error) {
    auto keys = loadTrustedPresetKeys(configDir);
    const auto it = std::ranges::find(keys, publicHex);
    if (it == keys.end()) return true;
    keys.erase(it);
    toml::table table;
    table.insert_or_assign("mode", std::string(presetTrustModeName(presetTrustMode(configDir))));
    toml::array array;
    for (const auto& key : keys) array.push_back(key);
    table.insert_or_assign("trusted_keys", std::move(array));
    std::ostringstream oss;
    oss << table;
    const auto path = presetSigningPolicyPath(configDir);
    if (!writeTextFileAtomic(path, oss.str())) {
      error = "failed to write trust policy";
      return false;
    }
    return true;
  }

  const char* presetTrustName(PresetTrust trust) {
    switch (trust) {
    case PresetTrust::Disabled:
      return "disabled";
    case PresetTrust::Unsigned:
      return "unsigned";
    case PresetTrust::Untrusted:
      return "untrusted";
    case PresetTrust::Invalid:
      return "invalid";
    case PresetTrust::Valid:
      return "valid";
    }
    return "unknown";
  }

  const char* presetTrustModeName(PresetTrustMode mode) {
    switch (mode) {
    case PresetTrustMode::Off:
      return "off";
    case PresetTrustMode::Warn:
      return "warn";
    case PresetTrustMode::Require:
      return "require";
    }
    return "warn";
  }

  bool parsePresetTrustMode(std::string_view name, PresetTrustMode& mode) {
    if (name == "off") {
      mode = PresetTrustMode::Off;
      return true;
    }
    if (name == "warn") {
      mode = PresetTrustMode::Warn;
      return true;
    }
    if (name == "require") {
      mode = PresetTrustMode::Require;
      return true;
    }
    return false;
  }

} // namespace aurora::security
