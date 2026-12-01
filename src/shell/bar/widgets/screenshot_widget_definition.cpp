#include "shell/bar/widgets/screenshot_widget_definition.h"

#include "shell/bar/glyph_button_definition.h"

const aurora::bar::WidgetDefinition<ScreenshotWidget::Options>& screenshotWidgetDefinition() {
  using Options = ScreenshotWidget::Options;

  static const aurora::bar::WidgetDefinition<Options> definition{
      .type = "screenshot",
      .fields = aurora::bar::glyphButtonFields<Options>(),
  };
  return definition;
}
