--!nonstrict
-- Bar widget: shows the name of the currently applied theme. Click the glyph to
-- open the Theme Switcher carousel.

local themes = require("./themes.luau")

local function render()
	barWidget.setGlyph("palette")
	local current = themes.byId(themes.lastAppliedId())
	barWidget.setText((current and current.title) or aurora.tr("widget.label"))
end

render()
aurora.state.watch("lastAppliedId", render)
aurora.state.watch("themes", render)

function onClick()
	aurora.togglePanel("theblackdon/theme-switcher:carousel")
end
