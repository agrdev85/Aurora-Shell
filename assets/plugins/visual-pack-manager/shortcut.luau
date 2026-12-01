--!nonstrict
local BIN = "aurora-shell"

local function configDir()
	local env = aurora.getEnv("AURORA_CONFIG_HOME")
	if env and env ~= "" then
		return env .. "/aurora"
	end
	local xdg = aurora.getEnv("XDG_CONFIG_HOME")
	if xdg and xdg ~= "" then
		return xdg .. "/aurora-shell"
	end
	local home = aurora.getEnv("HOME")
	if home and home ~= "" then
		return home .. "/.config/aurora-shell"
	end
	return ""
end

shortcut.setLabel(aurora.tr("title"))
shortcut.setIcon("palette")

function onClick()
	local pack = aurora.getConfig("pack")
	if pack ~= "aurora" and pack ~= "catppuccin-mocha" then
		pack = "cristal-neon"
	end

	local dir = configDir()
	if dir == "" then
		return
	end
	local presetPath = dir .. "/.aurora-preset"

	if pack == "aurora" then
		aurora.removeFile(presetPath)
		aurora.runAsync({ BIN, "msg", "config-reload" })
		return
	end

	local source = aurora.pluginDir() .. "/presets/" .. pack .. ".toml"
	local body = aurora.readFile(source)
	if not body or body == "" then
		return
	end
	aurora.mkdirAll(dir)
	aurora.writeFile(presetPath, body)
	aurora.runAsync({ BIN, "msg", "config-reload" })
end
