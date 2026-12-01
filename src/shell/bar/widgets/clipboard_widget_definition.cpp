#include "shell/bar/widgets/clipboard_widget_definition.h"

#include "shell/bar/glyph_button_definition.h"

const aurora::bar::WidgetDefinition<ClipboardWidget::Options>& clipboardWidgetDefinition() {
  using Options = ClipboardWidget::Options;

  static const aurora::bar::WidgetDefinition<Options> definition{
      .type = "clipboard",
      .fields = aurora::bar::glyphButtonFields<Options>(),
      .glyph = [](const Options& options) { return options.glyph; },
  };
  return definition;
}
