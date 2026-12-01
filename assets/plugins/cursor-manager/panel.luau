--!nonstrict
local PANEL = "agrstudio/cursor-manager:manager"
local SIZES = { "24", "32", "48", "64" }
local ROOTS = { "~/.icons", "~/.local/share/icons", "/usr/share/icons", "/usr/local/share/icons" }

local state = { theme = "", size = "24", themes = {} }

local function tr(key)
	return aurora.tr(key)
end

local function indexOf(list, value)
	for index, item in ipairs(list) do
		if item == value then
			return index - 1
		end
	end
	return -1
end

local function stateFile()
	return aurora.pluginDataDir() .. "/state.json"
end

local function save()
	aurora.mkdirAll(aurora.pluginDataDir())
	aurora.writeFile(stateFile(), aurora.json.encode({ theme = state.theme, size = state.size }))
end

local function load()
	local path = stateFile()
	if not aurora.fileExists(path) then
		return
	end
	local decoded = aurora.json.decode(aurora.readFile(path) or "")
	if type(decoded) ~= "table" then
		return
	end
	if type(decoded.theme) == "string" then
		state.theme = decoded.theme
	end
	if type(decoded.size) == "string" then
		state.size = decoded.size
	end
end

local function scan()
	local seen = {}
	state.themes = {}
	for _, root in ipairs(ROOTS) do
		local base = aurora.expandPath(root)
		for _, name in ipairs(aurora.listDir(base) or {}) do
			if name:sub(1, 1) ~= "." and not seen[name] then
				local entries = aurora.listDir(base .. "/" .. name .. "/cursors") or {}
				if #entries > 0 then
					seen[name] = true
					table.insert(state.themes, name)
				end
			end
		end
	end
	table.sort(state.themes, function(a, b)
		return a:lower() < b:lower()
	end)
end

local function detect()
	if not aurora.commandExists("gsettings") then
		return
	end
	aurora.runAsync({ "gsettings", "get", "org.gnome.desktop.interface", "cursor-theme" }, function(result)
		if result == nil or result.exitCode ~= 0 then
			return
		end
		local value = aurora.string.trim(result.stdout or ""):gsub("^'", ""):gsub("'$", "")
		if value ~= "" then
			state.theme = value
			render()
		end
	end)
	aurora.runAsync({ "gsettings", "get", "org.gnome.desktop.interface", "cursor-size" }, function(result)
		if result == nil or result.exitCode ~= 0 then
			return
		end
		local value = aurora.string.trim(result.stdout or "")
		for _, size in ipairs(SIZES) do
			if size == value then
				state.size = size
				render()
				return
			end
		end
	end)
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

local function writeAt(relative, content)
	local path = aurora.expandPath("~/" .. relative)
	local dir = path:match("^(.*)/[^/]+$")
	if dir ~= nil then
		aurora.mkdirAll(dir)
	end
	aurora.writeFile(path, content)
end

local function writeSettings()
	for _, file in ipairs({ ".config/gtk-3.0/settings.ini", ".config/gtk-4.0/settings.ini" }) do
		writeAt(file, "[Settings]\ngtk-cursor-theme-name=" .. state.theme .. "\ngtk-cursor-theme-size=" .. state.size .. "\n")
	end
	writeAt(".icons/default/index.theme", "[Icon Theme]\nInherits=" .. state.theme .. "\n")
end

local function render()
	local options = state.themes
	if #options == 0 then
		options = { tr("no_themes") }
	end
	panel.render(ui.column({ gap = 14, padding = 18, fill = "surface_container" }, {
		ui.column({ gap = 4 }, {
			ui.label({ text = tr("title"), fontSize = 18, fontWeight = "bold" }),
			ui.label({ text = tr("subtitle"), color = "on_surface_variant" }),
		}),
		ui.separator(),
		ui.column({ gap = 6 }, {
			ui.label({ text = tr("theme"), fontWeight = "bold" }),
			ui.select({
				options = options,
				selectedIndex = indexOf(state.themes, state.theme),
				placeholder = tr("no_themes"),
				enabled = #state.themes > 0,
				onChange = "onThemeChange",
			}),
		}),
		ui.column({ gap = 6 }, {
			ui.label({ text = tr("size"), fontWeight = "bold" }),
			ui.select({
				options = SIZES,
				selectedIndex = indexOf(SIZES, state.size),
				onChange = "onSizeChange",
			}),
		}),
		ui.column({ gap = 8 }, {
			ui.button({ text = tr("apply"), glyph = "check", variant = "primary", onClick = "onApply" }),
			ui.row({ gap = 8 }, {
				ui.button({ text = tr("refresh"), glyph = "refresh", variant = "outline", onClick = "onRefresh" }),
				ui.button({ text = tr("reset"), glyph = "arrow-back-up", variant = "ghost", onClick = "onReset" }),
				ui.button({ text = tr("close"), glyph = "close", variant = "ghost", onClick = "onClose" }),
			}),
		}),
	}))
end

function onThemeChange(index)
	state.theme = state.themes[tonumber(index) + 1] or ""
	save()
	render()
end

function onSizeChange(index)
	state.size = SIZES[tonumber(index) + 1] or "24"
	save()
	render()
end

function onApply()
	if state.theme == "" then
		aurora.notifyError(tr("title"), tr("no_themes"))
		return
	end
	if not aurora.commandExists("gsettings") then
		aurora.notifyError(tr("title"), tr("missing_gsettings"))
		return
	end
	save()
	runChain({
		{ "gsettings", "set", "org.gnome.desktop.interface", "cursor-theme", state.theme },
		{ "gsettings", "set", "org.gnome.desktop.interface", "cursor-size", state.size },
	}, function(ok, err)
		if not ok then
			aurora.notifyError(tr("title"), err ~= "" and err or tr("failed"))
			return
		end
		writeSettings()
		aurora.notify(tr("title"), tr("applied"))
	end)
end

function onReset()
	if not aurora.commandExists("gsettings") then
		aurora.notifyError(tr("title"), tr("missing_gsettings"))
		return
	end
	runChain({
		{ "gsettings", "reset", "org.gnome.desktop.interface", "cursor-theme" },
		{ "gsettings", "reset", "org.gnome.desktop.interface", "cursor-size" },
	}, function(ok, err)
		if not ok then
			aurora.notifyError(tr("title"), err ~= "" and err or tr("failed"))
			return
		end
		aurora.removeFile(aurora.expandPath("~/.icons/default/index.theme"))
		state.theme = ""
		state.size = "24"
		save()
		render()
		aurora.notify(tr("title"), tr("reset_done"))
	end)
end

function onRefresh()
	scan()
	detect()
	render()
end

function onClose()
	panel.close()
end

function onOpen()
	load()
	scan()
	detect()
	render()
end
