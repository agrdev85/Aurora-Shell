--!nonstrict
local PANEL = "agrstudio/bar-builder:builder"
local BIN = "aurora-shell"
local SECTIONS = { "start", "center", "end" }

local MODULES = {
	{ id = "launcher", label = "Launcher", glyph = "search" },
	{ id = "wallpaper", label = "Wallpaper", glyph = "wallpaper-selector" },
	{ id = "workspaces", label = "Workspaces", glyph = "layout-grid" },
	{ id = "taskbar", label = "Taskbar", glyph = "apps" },
	{ id = "clock", label = "Clock", glyph = "clock" },
	{ id = "media", label = "Media", glyph = "disc" },
	{ id = "tray", label = "Tray", glyph = "apps" },
	{ id = "notifications", label = "Notifications", glyph = "bell" },
	{ id = "clipboard", label = "Clipboard", glyph = "clipboard" },
	{ id = "network", label = "Network", glyph = "wifi-off" },
	{ id = "bluetooth", label = "Bluetooth", glyph = "bluetooth" },
	{ id = "volume", label = "Volume", glyph = "volume-high" },
	{ id = "brightness", label = "Brightness", glyph = "brightness-high" },
	{ id = "battery", label = "Battery", glyph = "battery-4" },
	{ id = "control-center", label = "Control center", glyph = "aurora" },
	{ id = "session", label = "Session", glyph = "shutdown" },
	{ id = "settings", label = "Settings", glyph = "settings" },
	{ id = "sysmon", label = "System monitor", glyph = "cpu-usage" },
	{ id = "weather", label = "Weather", glyph = "weather-cloud" },
	{ id = "spacer", label = "Spacer", glyph = "arrows-horizontal" },
}

local DEFAULTS = {
	bar = "main",
	start = { "launcher", "wallpaper", "workspaces" },
	center = { "clock" },
	["end"] = { "media", "tray", "notifications", "clipboard", "network", "bluetooth", "volume", "brightness", "battery", "control-center", "session" },
}

local model = {
	bar = DEFAULTS.bar,
	start = {},
	center = {},
	["end"] = {},
}

local status = ""

local function tr(key)
	return aurora.tr(key)
end

local function copyList(list)
	local out = {}
	for index, value in ipairs(list) do
		out[index] = value
	end
	return out
end

local function resetModel()
	model.bar = DEFAULTS.bar
	model.start = copyList(DEFAULTS.start)
	model.center = copyList(DEFAULTS.center)
	model["end"] = copyList(DEFAULTS["end"])
end

local function stateFile()
	return aurora.pluginDataDir() .. "/state.json"
end

local function save()
	aurora.mkdirAll(aurora.pluginDataDir())
	aurora.writeFile(stateFile(), aurora.json.encode({
		bar = model.bar,
		start = model.start,
		center = model.center,
		["end"] = model["end"],
	}))
end

local function load()
	resetModel()
	local path = stateFile()
	if not aurora.fileExists(path) then
		return
	end
	local decoded = aurora.json.decode(aurora.readFile(path) or "")
	if type(decoded) ~= "table" then
		return
	end
	if type(decoded.bar) == "string" and decoded.bar ~= "" then
		model.bar = decoded.bar
	end
	for _, section in ipairs(SECTIONS) do
		if type(decoded[section]) == "table" then
			local values = {}
			for _, value in ipairs(decoded[section]) do
				if type(value) == "string" then
					table.insert(values, value)
				end
			end
			model[section] = values
		end
	end
end

local function moduleInfo(id)
	for _, module in ipairs(MODULES) do
		if module.id == id then
			return module
		end
	end
	return { id = id, label = id, glyph = "apps" }
end

local function gap(section, index)
	return ui.dropZone({
		key = "gap-" .. section .. "-" .. index,
		accepts = { "bar-module", "bar-order" },
		value = section .. ":" .. index,
		onDrop = "onDrop",
		height = 3,
		expandOnDrag = true,
		hitSlop = 28,
	})
end

local function itemRow(section, index, id)
	local module = moduleInfo(id)
	return ui.row({ key = "row-" .. section .. "-" .. index, gap = 8, align = "center" }, {
		ui.dragSource({
			key = "grip-" .. section .. "-" .. index,
			dragType = "bar-order",
			payload = section .. ":" .. index,
			previewAncestor = 1,
			liftFromLayout = true,
			width = 24,
			height = 24,
		}, {
			ui.glyph({ name = "menu-2", size = 14 }),
		}),
		ui.glyph({ name = module.glyph, size = 15 }),
		ui.label({ text = module.label, flexGrow = 1 }),
		ui.button({
			glyph = "x",
			variant = "ghost",
			controlSize = "sm",
			onClick = function()
				table.remove(model[section], index)
				save()
				render()
			end,
		}),
	})
end

local function sectionColumn(section)
	local children = {
		ui.row({ gap = 8, align = "center" }, {
			ui.label({ text = tr(section), fontWeight = "bold", flexGrow = 1 }),
			ui.button({
				glyph = "trash",
				variant = "ghost",
				controlSize = "sm",
				onClick = function()
					model[section] = {}
					save()
					render()
				end,
			}),
		}),
	}
	for index, id in ipairs(model[section]) do
		table.insert(children, gap(section, index))
		table.insert(children, itemRow(section, index, id))
	end
	table.insert(children, gap(section, #model[section] + 1))
	table.insert(children, ui.dropZone({
		key = "zone-" .. section,
		accepts = { "bar-module", "bar-order" },
		value = section .. ":" .. (#model[section] + 1),
		onDrop = "onDrop",
		minHeight = 42,
		padding = 10,
		radius = 8,
		fill = "surface_container",
	}, {
		ui.label({ text = tr("drop_here"), color = "on_surface_variant" }),
	}))
	return ui.column({ gap = 2, padding = 10, radius = 10, fill = "surface_variant" }, children)
end

local function paletteColumn()
	local children = {
		ui.label({ text = tr("palette"), fontWeight = "bold" }),
	}
	for _, module in ipairs(MODULES) do
		table.insert(children, ui.dragSource({
			key = "palette-" .. module.id,
			dragType = "bar-module",
			payload = module.id,
			grabCursor = false,
			width = 180,
			height = 34,
			padding = 6,
			radius = 8,
			fill = "surface_container",
			onClick = function()
				table.insert(model["end"], module.id)
				save()
				render()
			end,
		}, {
			ui.glyph({ name = module.glyph, size = 14 }),
			ui.label({ text = module.label, flexGrow = 1 }),
		}))
	end
	return ui.scroll({ flexGrow = 1, gap = 6, padding = 4 }, children)
end

local function tomlArray(list)
	local parts = {}
	for _, value in ipairs(list) do
		table.insert(parts, '"' .. value .. '"')
	end
	return "[" .. table.concat(parts, ", ") .. "]"
end

local function runChain(commands, done, index)
	index = index or 1
	if index > #commands then
		done(true, "")
		return
	end
	aurora.runAsync(commands[index], function(result)
		if result == nil or result.exitCode ~= 0 then
			done(false, result and result.stderr or "")
			return
		end
		runChain(commands, done, index + 1)
	end)
end

local function render()
	panel.render(ui.column({ gap = 14, padding = 16, fill = "surface_container" }, {
		ui.row({ gap = 10, align = "center" }, {
			ui.label({ text = tr("title"), fontSize = 18, fontWeight = "bold", flexGrow = 1 }),
			ui.label({ text = tr("bar_name") }),
			ui.input({ key = "bar-name", value = model.bar, width = 140, onChange = "onBarChange" }),
		}),
		ui.label({ text = status, color = "on_surface_variant" }),
		ui.row({ gap = 14, flexGrow = 1 }, {
			ui.column({ width = 210, gap = 8, padding = 10, radius = 10, fill = "surface_variant" }, {
				paletteColumn(),
			}),
			ui.scroll({ flexGrow = 1, gap = 12, padding = 4 }, {
				sectionColumn("start"),
				sectionColumn("center"),
				sectionColumn("end"),
			}),
		}),
		ui.row({ gap = 8 }, {
			ui.button({ text = tr("apply"), glyph = "check", variant = "primary", onClick = "onApply" }),
			ui.button({ text = tr("reset"), glyph = "arrow-back-up", variant = "outline", onClick = "onReset" }),
			ui.button({ text = tr("close"), glyph = "close", variant = "ghost", onClick = "onClose" }),
		}),
	}))
end

function onBarChange(value)
	if value ~= nil and value ~= "" then
		model.bar = value
		save()
	end
end

function onDrop(payload, target)
	local targetSection, rawIndex = string.match(target or "", "^([^:]+):(%d+)$")
	if targetSection == nil then
		return
	end
	local targetIndex = tonumber(rawIndex) or (#model[targetSection] + 1)
	targetIndex = math.max(1, math.min(targetIndex, #model[targetSection] + 1))
	if string.find(payload or "", ":", 1, true) ~= nil then
		local fromSection, rawFrom = string.match(payload, "^([^:]+):(%d+)$")
		if fromSection == nil then
			return
		end
		local fromIndex = tonumber(rawFrom)
		if fromIndex == nil or fromIndex < 1 or fromIndex > #model[fromSection] then
			return
		end
		local item = table.remove(model[fromSection], fromIndex)
		if fromSection == targetSection and fromIndex < targetIndex then
			targetIndex = targetIndex - 1
		end
		targetIndex = math.max(1, math.min(targetIndex, #model[targetSection] + 1))
		table.insert(model[targetSection], targetIndex, item)
	else
		table.insert(model[targetSection], targetIndex, payload)
	end
	save()
	render()
end

function onApply()
	local prefix = "bar." .. model.bar .. "."
	local commands = {
		{ BIN, "msg", "config-set", "bar.order", tomlArray({ model.bar }) },
		{ BIN, "msg", "config-set", prefix .. "start", tomlArray(model.start) },
		{ BIN, "msg", "config-set", prefix .. "center", tomlArray(model.center) },
		{ BIN, "msg", "config-set", prefix .. "end", tomlArray(model["end"]) },
		{ BIN, "msg", "config-set", prefix .. "capsule", "true" },
		{ BIN, "msg", "config-set", prefix .. "capsule_fill", '"surface_container"' },
		{ BIN, "msg", "config-set", prefix .. "capsule_border", '""' },
		{ BIN, "msg", "config-set", prefix .. "capsule_border_width", "1.0" },
	}
	save()
	status = tr("applying")
	render()
	runChain(commands, function(ok, err)
		status = ok and tr("applied") or tr("failed") .. ": " .. err
		render()
		if ok then
			aurora.notify(tr("title"), tr("applied"))
		else
			aurora.notifyError(tr("title"), status)
		end
	end)
end

function onReset()
	resetModel()
	save()
	render()
	onApply()
end

function onClose()
	panel.close()
end

function onOpen()
	status = ""
	load()
	render()
end
