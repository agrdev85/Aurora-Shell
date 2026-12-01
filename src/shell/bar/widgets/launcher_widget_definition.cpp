#include "shell/bar/widgets/launcher_widget_definition.h"

#include "shell/bar/glyph_button_definition.h"

const aurora::bar::WidgetDefinition<LauncherWidget::Options>& launcherWidgetDefinition() {
  using Options = LauncherWidget::Options;

  static const aurora::bar::WidgetDefinition<Options> definition{
      .type = "launcher",
      .fields = aurora::bar::glyphButtonFields<Options>(),
      .glyph = [](const Options& options) { return options.glyph; },
  };
  return definition;
}
