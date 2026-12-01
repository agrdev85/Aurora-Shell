#include "shell/bar/widgets/test_widget_definition.h"

const aurora::bar::WidgetDefinition<std::monostate>& testWidgetDefinition() {
  static const aurora::bar::WidgetDefinition<std::monostate> definition{
      .type = "test",
  };
  return definition;
}
