#pragma once

#include <string>
#include <string_view>

class AccountsService;
class ConfigService;
struct Config;

namespace shell {

  enum class AvatarApplyError {
    None,
    InvalidPath,
    LoadFailed,
    WriteFailed,
    AccountsFailed,
    ConfigFailed,
  };

  struct [[nodiscard]] AvatarApplyResult {
    AvatarApplyError error = AvatarApplyError::None;

    bool success() const noexcept { return error == AvatarApplyError::None; }
  };

  std::string resolvedAvatarPath(const AccountsService* accounts, const Config& config, std::string_view wallpaperPath = {});

  // Prefer shell.avatar_path for rendering when set so UI updates immediately after
  // applyAvatarPath; AccountsService IconFile keeps a stable path and updates async.
  // When useWallpaperAsAvatar is set, a non-empty wallpaperPath wins over both.
  std::string avatarDisplayPath(const AccountsService* accounts, const Config& config, std::string_view wallpaperPath = {});

  // Persists shell.avatar_path and updates AccountsService when it is connected.
  // Large images are center-cropped and downscaled before AccountsService accepts them.
  AvatarApplyResult applyAvatarPath(AccountsService* accounts, ConfigService* config, std::string_view path);

  // Regenerates avatar_dynamic.png (256px) from the current wallpaper and points
  // AccountsService (or ~/.face as fallback) at it; when the toggle is off, restores
  // the manual avatar instead. Does not change shell.avatar_path.
  AvatarApplyResult syncDynamicAvatar(AccountsService* accounts, ConfigService* config);

  const char* avatarApplyErrorTranslationKey(AvatarApplyError error) noexcept;

} // namespace shell
