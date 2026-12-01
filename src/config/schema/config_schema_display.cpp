#include "config/config_types.h"
#include "config/schema/config_schema.h"
#include "config/schema/config_schema_fields.h"
#include "config/schema/engine.h"
#include "config/schema/ranges.h"

#include <string>
#include <string_view>

namespace aurora::config::schema {

  namespace {

    const Schema<DisplayOutputConfig>& displayOutputSchema() {
      static const Schema<DisplayOutputConfig> s = {
          field(&DisplayOutputConfig::mode, "mode"),
          field(&DisplayOutputConfig::scale, "scale", kScaleRange),
          field(&DisplayOutputConfig::transform, "transform"),
          field(&DisplayOutputConfig::enabled, "enabled"),
      };
      return s;
    }

  } // namespace

  const Schema<DisplayConfig>& displaySchema() {
    static const Schema<DisplayConfig> s = {
        namedMap<DisplayConfig, DisplayOutputConfig>(
            &DisplayConfig::outputs,
            "output",
            displayOutputSchema(),
            [](DisplayOutputConfig& output, std::string_view name) { output.name = std::string(name); },
            [](const DisplayOutputConfig& output) { return output.name; }
        ),
    };
    return s;
  }

} // namespace aurora::config::schema
