--[[
	evo.lua: switch from neutrino to evo

	Writes "evo" to /var/etc/.start-app and ends neutrino, with
	/tmp/.start-app there: /etc/init.d/start-app reads the setting again
	then and runs /usr/bin/evo.sh (as tvheadend-switch does it). Images from
	before start-app: /var/etc/.evo and a restart of neutrino, start_neutrino
	sees the flag. Back to neutrino: evo's settings, System → "Zu Neutrino
	wechseln".
]]

local EVO_SH = "/usr/bin/evo.sh"

local function exists(path)
	local f = io.open(path, "r")
	if f then f:close() return true end
	return false
end

if not exists(EVO_SH) or not exists("/usr/bin/evod") then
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

-- whether init runs start-app
local start_app = false
local inittab = io.open("/etc/inittab", "r")
if inittab then
	for line in inittab:lines() do
		if line:match("^[^#].*/start%-app") then start_app = true end
	end
	inittab:close()
end

local FLAG = start_app and "/var/etc/.start-app" or "/var/etc/.evo"
local f = io.open(FLAG, "w")
if not f then
	messagebox.exec{caption = "evo", text = "Kann " .. FLAG .. " nicht anlegen.", buttons = { "ok" }}
	return
end
if start_app then f:write("evo\n") end
f:close()

-- from outside, once the plugin has returned; neutrino.sh first, so that it
-- does not start neutrino again
if start_app then
	os.execute("(sleep 2; : > /tmp/.start-app; killall neutrino.sh; killall neutrino) >/dev/null 2>&1 </dev/null &")
else
	os.execute("(sleep 1; wget -q -O- http://127.0.0.1/control/restart) >/dev/null 2>&1 &")
end
