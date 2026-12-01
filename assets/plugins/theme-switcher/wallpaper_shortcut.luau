--!nonstrict
-- Control center shortcut tile that opens the wallpapers panel for the currently
-- applied theme. Also triggerable via IPC so it can be bound to a key:
--   aurora-shell msg plugin theblackdon/theme-switcher:wallpaper all open

local function render()
	shortcut.setLabel(aurora.tr("wallpapers.shortcut"))
	shortcut.setIcon("photo")
end

local function openPanel()
	aurora.togglePanel("theblackdon/theme-switcher:wallpapers")
end

render()

function onClick()
	openPanel()
end

function onIpc()
	openPanel()
end
