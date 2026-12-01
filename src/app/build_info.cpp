#include "app/build_info.h"

#include "aurora_git_revision.h"

namespace aurora::build_info {

  std::string_view version() noexcept { return AURORA_VERSION; }

  std::string_view revision() noexcept { return AURORA_GIT_REVISION; }

  std::string displayVersion() { return std::string(version()); }

} // namespace aurora::build_info
