#include "shell/bar/widgets/caffeine_widget_definition.h"

const aurora::bar::WidgetDefinition<std::monostate>& caffeineWidgetDefinition() {
  static const aurora::bar::WidgetDefinition<std::monostate> definition{
      .type = "caffeine",
  };
  return definition;
}
