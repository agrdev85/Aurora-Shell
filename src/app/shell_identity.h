#pragma once

#include "core/application_identity.h"

// The shell's library identity: ~/.config/aurora-shell, aurora-shell.log, AURORA_* environment variables.
inline ApplicationIdentity shellApplicationIdentity() { return {.name = "aurora-shell", .envPrefix = "AURORA"}; }
