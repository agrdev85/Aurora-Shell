#include "shell/aurora_glass_tokens.h"
#include "tests/test_check.h"

namespace {

  void checkTokenClamps() {
    const auto runtime = aurora::neon::defaultEffectsRuntime();
    aurora::neon::setEffectsRuntime(runtime);
    for (int i = 0; i < 7; ++i) {
      const auto surface = static_cast<aurora::neon::EffectSurface>(i);
      for (const float scale : {1.0F, 1.25F, 1.5F, 2.0F}) {
        const auto tokens = aurora::glass::tokensFor(surface, scale);
        TEST_CHECK(tokens.radius >= 8.0F);
        TEST_CHECK(tokens.borderAlpha >= 0.08F && tokens.borderAlpha <= 0.60F);
        TEST_CHECK(tokens.fillAlpha >= 0.04F && tokens.fillAlpha <= 0.28F);
        TEST_CHECK(tokens.washAlpha >= 0.02F && tokens.washAlpha <= 0.22F);
        TEST_CHECK(tokens.glowAlpha >= 0.0F && tokens.glowAlpha <= 0.40F);
      }
    }
  }

  void checkRuntimeDegradation() {
    auto runtime = aurora::neon::defaultEffectsRuntime();
    aurora::neon::setEffectsRuntime(runtime);
    TEST_CHECK(aurora::neon::opacityScale(aurora::neon::EffectSurface::ControlCenter) > 0.0F);
    TEST_CHECK(aurora::neon::glowIntensityScale(aurora::neon::EffectSurface::ControlCenter) > 0.0F);

    runtime.enabled = false;
    aurora::neon::setEffectsRuntime(runtime);
    TEST_CHECK(aurora::neon::opacityScale(aurora::neon::EffectSurface::ControlCenter) == 0.0F);
    TEST_CHECK(aurora::neon::glowIntensityScale(aurora::neon::EffectSurface::ControlCenter) == 0.0F);
    TEST_CHECK(aurora::neon::radiusScale(aurora::neon::EffectSurface::ControlCenter) > 0.0F);

    runtime.enabled = true;
    runtime.surfaces[static_cast<std::size_t>(aurora::neon::EffectSurface::Settings)].enabled = false;
    aurora::neon::setEffectsRuntime(runtime);
    TEST_CHECK(aurora::neon::opacityScale(aurora::neon::EffectSurface::Settings) == 0.0F);
    TEST_CHECK(aurora::neon::opacityScale(aurora::neon::EffectSurface::ControlCenter) > 0.0F);
    aurora::neon::setEffectsRuntime(aurora::neon::defaultEffectsRuntime());
  }

} // namespace

int main() {
  checkTokenClamps();
  checkRuntimeDegradation();
  return 0;
}
