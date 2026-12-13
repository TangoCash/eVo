--[[
	evo.lua: switch from neutrino to evo

	Sets /var/etc/.evo and restarts neutrino (as the service menu's
	restart does); start_neutrino sees the flag before the next start and
	runs /etc/init.d/start_evo instead. Back to neutrino: evo's settings,
	System → "Zu Neutrino wechseln".
]]

local FLAG = "/var/etc/.evo"
local START_EVO = "/etc/init.d/start_evo"

local function exists(path)
	local f = io.open(path, "r")
	if f then f:close() return true end
	return false
end

if not exists(START_EVO) or not exists("/usr/bin/evod") then
	messagebox.exec{caption = "evo", text = "evo ist nicht installiert.", buttons = { "ok" }}
	return
end

local answer = messagebox.exec{
	caption = "evo",
	text = "Zu evo wechseln?\n\nNeutrino wird beendet, evo startet an seiner Stelle.",
	icon = "info",
	buttons = { "yes", "no" },
	default = "no",
}
if answer ~= "yes" then
	return
end

local f = io.open(FLAG, "w")
if not f then
	messagebox.exec{caption = "evo", text = "Kann " .. FLAG .. " nicht anlegen.", buttons = { "ok" }}
	return
end
f:close()

-- the restart from outside, once the plugin has returned
os.execute("(sleep 1; wget -q -O- http://127.0.0.1/control/restart) >/dev/null 2>&1 &")
