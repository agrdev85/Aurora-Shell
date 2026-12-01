#pragma once

#include "shell/aurora_neon_style.h"

#include <algorithm>

namespace aurora::glass {

  struct Tokens {
    float radius = 20.0F;
    float borderAlpha = 0.42F;
    float fillAlpha = 0.14F;
    float washAlpha = 0.08F;
    float glowAlpha = 0.18F;
  };

  inline Tokens tokensFor(aurora::neon::EffectSurface surface, float scale = 1.0F) {
    const float r = aurora::neon::radiusScale(surface);
    const float o = aurora::neon::opacityScale(surface);
    Tokens t;
    t.radius = std::max(8.0F, 20.0F * r * scale);
    t.borderAlpha = std::clamp(0.18F + 0.24F * o, 0.08F, 0.60F);
    t.fillAlpha = std::clamp(0.06F + 0.12F * o, 0.04F, 0.28F);
    t.washAlpha = std::clamp(0.04F + 0.10F * o, 0.02F, 0.22F);
    t.glowAlpha = std::clamp(0.08F + 0.18F * aurora::neon::glowIntensityScale(surface), 0.0F, 0.40F);
    return t;
  }

} // namespace aurora::glass
