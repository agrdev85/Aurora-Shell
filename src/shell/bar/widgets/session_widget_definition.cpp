#include "shell/bar/widgets/session_widget_definition.h"

#include "shell/bar/glyph_button_definition.h"

const aurora::bar::WidgetDefinition<SessionWidget::Options>& sessionWidgetDefinition() {
  using Options = SessionWidget::Options;

  static const aurora::bar::WidgetDefinition<Options> definition{
      .type = "session",
      .fields = aurora::bar::glyphButtonFields<Options>(),
      .glyph = [](const Options& options) { return options.glyph; },
  };
  return definition;
}
