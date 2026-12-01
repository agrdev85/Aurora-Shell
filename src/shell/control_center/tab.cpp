#include "shell/control_center/tab.h"

#include "shell/aurora_neon_style.h"
#include "ui/builders.h"

#include <memory>

namespace control_center {

  void applySectionCardStyle(Flex& card, float scale, float fillOpacity) {
    aurora::neon::applyGlassCard(card, scale, fillOpacity);
    card.setDirection(FlexDirection::Vertical);
    card.setAlign(FlexAlign::Stretch);
    card.setGap(Style::spaceXs * 1.5F * scale);
    card.setPadding((Style::spaceSm + Style::spaceXs * 0.5F) * scale);
  }

  Label* addTitle(Flex& parent, const std::string& text, float scale) {
    Label* ptr = nullptr;
    auto label = ui::label({
        .out = &ptr,
        .text = text,
        .fontSize = Style::fontSizeBody * scale,
        .fontWeight = FontWeight::Bold,
        .color = colorSpecFromRole(ColorRole::OnSurface),
        .configure = [scale](Label& glowLabel) { aurora::neon::applyTextGlow(glowLabel, scale); },
    });
    parent.addChild(std::move(label));
    return ptr;
  }

  std::unique_ptr<Flex> makeCardHeaderRow(const std::string& title, float scale) {
    return ui::row(
        {.align = FlexAlign::Center, .gap = Style::spaceSm * scale, .minHeight = Style::controlHeightSm * scale},
        ui::label({
            .text = title,
            .fontSize = Style::fontSizeBody * scale,
            .fontWeight = FontWeight::Bold,
            .color = colorSpecFromRole(ColorRole::OnSurface),
            .flexGrow = 1.0F,
            .configure = [scale](Label& glowLabel) { aurora::neon::applyTextGlow(glowLabel, scale); },
        })
    );
  }

} // namespace control_center

std::unique_ptr<Flex> Tab::createHeaderActions() { return nullptr; }
