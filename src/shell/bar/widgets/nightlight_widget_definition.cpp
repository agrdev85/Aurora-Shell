#include "shell/bar/widgets/nightlight_widget_definition.h"

const aurora::bar::WidgetDefinition<std::monostate>& nightlightWidgetDefinition() {
  static const aurora::bar::WidgetDefinition<std::monostate> definition{
      .type = "nightlight",
  };
  return definition;
}
