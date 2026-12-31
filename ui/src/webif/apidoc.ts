/* Descriptions of evod's API routes for the web interface's API help
 * (webif/ApiHelp.tsx). The route list itself comes from evod (GET
 * /api/routes); a route missing here is shown as undocumented. Keep in step
 * with the modules' routes. */
export interface RouteDoc {
	/** one line: what it does */
	summary: string;
	/** query parameters: name -> meaning */
	query?: Record<string, string>;
	/** JSON body fields: name -> meaning (type, required/optional) */
	body?: Record<string, string>;
	/** what it answers, e.g. "Channel[]", "204", "{ state, position }" */
	answer?: string;
	/** anything worth knowing: side effects, events published, limits */
	note?: string;
}

const IMPORT_MODE = { mode: 'string, required: "overwrite" | "merge"' };

/** key: "METHOD /api/path/{param}" exactly as GET /api/routes gives it */
export const ROUTES: Record<string, RouteDoc> = {
	/* ------------------------------------------------------------ core */
	'GET /api/events': {
		summary: 'Server-sent event stream (text/event-stream) of everything published on evod\'s event bus.',
		answer: 'event stream: "event: <type>\\ndata: <JSON>"',
		note: 'Starts with "retry: 2000", a keepalive comment every 15 s without events; a stalled reader keeps the newest 256 events. Types the UI uses (ServerEvent): zap, epg, volume, recordings, timers, playlist, scan, signal, video, videomode, weather, theme, message ({text, seconds?: how long the TV shows it, key?: replaces the message with the same key}), standby, ca, ait, modules, playback, pip, tunershare (tuner sharing changed: reload GET /api/tunershare), waiputv (waipu.tv changed: reload GET /api/waiputv), listupdate (the ready-made channel lists were looked at or installed: reload GET /api/listupdate), storage (as GET /api/settings/storage), spectrum ({bands: 32 numbers 0..100, low to high, 40 Hz to 16 kHz}, every 40 ms while a playback without video plays, files or streams; for the moment heard). Internal bus events go out too (e.g. channels, logos, ci, update, tuned, pmt, ca-service, zapping {channelId} (a zap or standby begins), zap-request, time, remote-tuners, remote-tuner-lost, share-lost, recording-tuner-lost {tuner}: a remote tuner under a recording went, the recordings module moves it).',
	},
	'GET /api/login': {
		summary: 'Who is logged in to the web interface (session cookie evo_session).',
		answer: '{ user: string | null, phone: boolean }',
		note: 'Port 80 only. phone: the browser has the phone key (cookie evo_remote from the TV\'s QR code), so POST /api/webif/key works without the login.',
	},
	'POST /api/login': {
		summary: 'Log in to the web interface; sets the session cookie evo_session.',
		body: { user: 'string, required', password: 'string, required' },
		answer: '{ user }; 401 on wrong credentials',
		note: 'Port 80 only. A failed attempt is answered after 1 s. The session ends with the browser (no Max-Age).',
	},
	'PUT /api/login': {
		summary: 'Change the web interface password (logged in).',
		body: { password: 'string, required, 3-100 characters' },
		answer: '{ user }; 401 without a session',
		note: 'Port 80 only. Saved in api.secret.json.',
	},
	'POST /api/logout': {
		summary: 'End the web interface session and clear its cookie.',
		answer: '{}',
		note: 'Port 80 only.',
	},
	'GET /api/routes': {
		summary: 'All API routes registered in evod.',
		answer: '{ method, path, module, webif: null | "read" | "login", webifOnly?: string[] }[]',
		note: 'webif: what port 80 allows (null: port 8090 only). webifOnly: the route is open on port 80 for these paths only (e.g. /api/system/{action}: standby, wakeup, restart-ui, reboot, shutdown).',
	},
	'GET /api/modules': {
		summary: 'evod\'s feature modules and the features of the running ones.',
		answer: 'Modules',
	},
	'PUT /api/modules/{name}': {
		summary: 'Switch a module on or off.',
		body: { enabled: 'boolean, required' },
		answer: 'Modules',
		note: 'Saved in modules.json; takes effect when evod restarts.',
	},
	'GET /api/tokens': {
		summary: 'The API tokens (without the token itself).',
		answer: '{ id, name, created, hint }[]',
		note: 'hint: the token\'s last four characters.',
	},
	'POST /api/tokens': {
		summary: 'Create an API token.',
		body: {
			name: 'string, required, up to 60 characters',
			routes: 'string[], optional, 1 to 20: the only calls the token may make, "METHOD /api/path" (* for one path segment), e.g. "POST /api/tunershare/lease"',
		},
		answer: '201 { id, token, name, created, routes? }; 400 bad routes',
		note: 'The token is shown only in this answer. Tokens give access to port 8090 from off the box (Bearer header, evo_token cookie or ?token=); one with routes gets 403 "token-scope" for every other call. Pairing (tuner sharing) makes such a token.',
	},
	'DELETE /api/tokens/{id}': {
		summary: 'Revoke an API token.',
		answer: '204; 404 unknown id',
	},
	'GET /api/phone-remote': {
		summary: 'The phone key the TV shows as a QR code (made when there is none).',
		answer: '{ key }; 500 api.secret.json not written',
		note: 'Not on port 80. The QR code holds http://<box>/webif/?remote=<key>: port 80 sets the cookie evo_remote (a year) and goes on to /webif/#phone (the remote alone); with it POST /api/webif/key needs no login, everything else does.',
	},
	'POST /api/phone-remote/renew': {
		summary: 'A new phone key; phones with the old one lose the remote.',
		answer: '{ key }; 500 api.secret.json not written',
		note: 'Not on port 80.',
	},

	/* --------------------------------------------------------- channels */
	'GET /api/sources': {
		summary: 'TV channel count per source.',
		answer: '{ source: "sat" | "cable" | "terrestrial" | "iptv", channels, available }[]',
	},
	'GET /api/bouquets': {
		summary: 'Channel lists of a mode: TV — favourites, user and provider lists, "all-tv" last; radio — the radio lists, "all-radio"; IPTV — the playlists\' groups, "all-iptv".',
		query: { mode: 'tv (default) | radio | iptv', radio: '"true": the same as mode=radio (older clients)' },
		answer: 'Bouquet[]',
	},
	'GET /api/bouquets/{id}/channels': {
		summary: 'Channels of a list.',
		answer: 'Channel[]; 404 unknown list',
		note: 'id from GET /api/bouquets; "all-tv", "all-radio" (DVB) and "all-iptv" (TV and radio streams) are the complete lists; "new-tv" and "new-radio" what the upkeep (GET /api/settings/channels) added in the last 30 days, listed while there is something.',
	},
	'GET /api/channels/{id}': {
		summary: 'One channel.',
		answer: 'Channel; 404 unknown channel',
		note: 'gone: true — missing on its transponder for a week and at least three passes.',
	},
	'GET /api/channels/{id}/logo': {
		summary: 'The channel\'s logo file (its own IPTV logo, else what the logos module finds).',
		answer: 'image (png, jpeg, svg, webp, gif); 404 no logo',
	},
	'GET /api/channels/import': {
		summary: 'What neutrino\'s channel lists are and when evo last imported them.',
		answer: 'NeutrinoImportInfo',
	},
	'POST /api/channels/import': {
		summary: 'Import neutrino\'s channel lists (services.xml, bouquets) again.',
		body: IMPORT_MODE,
		answer: '{ mode, channels, lists, ... }',
		note: 'Favourites stay as far as their channels are left. Publishes event "channels".',
	},
	'PUT /api/bouquets/order': {
		summary: 'The order of the user\'s own lists (kind user); favourites stay first, provider lists in their places.',
		body: { ids: 'string[], required: list ids in the wanted order (u1-tv or u1-radio: a list holds both); lists left out keep their order after them' },
		answer: '204; 500 bouquets.json not written',
		note: 'Saved in bouquets.json. Publishes event "channels".',
	},
	'PUT /api/bouquets/{id}/name': {
		summary: 'Rename one of the user\'s own lists.',
		body: { name: 'string, required, up to 80 characters' },
		answer: '204; 409 not a list of the user\'s own',
		note: 'Saved in bouquets.json. Publishes event "channels".',
	},
	'POST /api/bouquets/{id}/move': {
		summary: 'Move a channel within a list: the favourites (fav) or one of the user\'s own.',
		body: { channel: 'string, required: channel id', index: 'number, required: its new place (0 = first), clamped' },
		answer: '204; 409 a list that cannot be sorted',
		note: 'A list holds TV and radio; the place counts within the part shown (u1-tv or u1-radio).',
	},
	'DELETE /api/bouquets/{id}/channels/{ch}': {
		summary: 'Take a channel out of the favourites (fav) or one of the user\'s own lists.',
		answer: '204; 409 a list nothing can be deleted from',
	},
	'PUT /api/favorites': {
		summary: 'Replace the favourites list.',
		body: { channels: 'string[], required: channel ids in order; unknown ids are dropped' },
		answer: '204',
	},

	/* -------------------------------------------------------------- dvb */
	'GET /api/current': {
		summary: 'What plays now: live channel or file/stream playback, with tracks, signal problem, CA, HbbTV apps.',
		answer: 'Current',
		note: 'bouquet: the list the last zap with a bouquet came from (kept in dvb.json); CH +/- step in it, the web interface opens it.',
	},
	'POST /api/zap': {
		summary: 'Switch to a channel, or step through the list.',
		body: {
			channel: 'string: channel id',
			step: 'number: +/- n channels (instead of channel)',
			bouquet: 'string, optional: with channel the list it was picked from (kept as the last one used), with step the list to step in (default: the last one used)',
		},
		answer: 'Current (+ message); 404 unknown channel, 400 neither channel nor step',
		note: 'A channel that does not play is still the current one: 200 with Current.problem (no-signal, no-tuner, stream-error, scrambled) and why in message.',
	},
	'PUT /api/current/audio': {
		summary: 'Select an audio track of the live channel or of the playback.',
		body: { track: 'number: track index / id (default 0)' },
		answer: '204; 404 unknown track',
	},
	'GET /api/tuners': {
		summary: 'The tuners with state, configuration, signal and FBC info.',
		query: { remote: '"true": also the other boxes\' tuners this box uses now (module tunershare; state, types, remote {box, boxName, tuner, free}, no configuration)' },
		answer: 'Tuner[]',
		note: 'state: idle, live, epg, recording, pip, scan, shared (lent to another box), off. Remote tuners come after the own ones and are taken only when none of the own fits.',
	},
	'PUT /api/tuners/{i}': {
		summary: 'Set a tuner\'s configuration (i: 0-based index).',
		body: { '(object)': 'TunerConfig, required; must contain mode' },
		answer: 'Tuner; 404 unknown tuner',
		note: 'Replaces the whole config; the DiSEqC/LNB state is sent anew: a tuner in use (live TV, recording, picture in picture, lent to another box) tunes its transponder again at once, the others on their next tune.',
	},
	'POST /api/tuners/import': {
		summary: 'Import neutrino\'s tuner settings (zapit frontend.conf).',
		body: IMPORT_MODE,
		answer: '{ mode, tunersChanged, lnbsAdded }; 404 no neutrino settings',
		note: 'overwrite: takes neutrino\'s config for every tuner it has; merge: only adds satellites (LNB entries) missing in evo. A changed tuner in use tunes again at once.',
	},
	'GET /api/satellites': {
		summary: 'Known satellites.',
		answer: 'Satellite[]',
	},
	'GET /api/scan': {
		summary: 'Status of the channel scan.',
		answer: 'ScanStatus',
	},
	'POST /api/scan': {
		summary: 'Start a channel scan.',
		body: {
			tuner: 'number, required: tuner index',
			kind: '"sat" (default) | "cable" | "terrestrial" (the tuner\'s mode)',
			satellites: 'number[], sat: positions (tenths of degrees) the tuner has an LNB for',
			region: 'string, cable/terrestrial: an id of GET /api/scan/regions, default "full" (the whole band)',
			network: 'boolean, default true: follow the NIT',
			freeOnly: 'boolean, default false',
			clear: 'boolean, default false',
		},
		answer: 'ScanStatus; 409 scan running / tuner recording or in PiP, 400 bad tuner, tuner not set up for the kind, no satellite or unknown region',
		note: 'Takes the tuner, even from live TV. Progress via event "scan".',
	},
	'GET /api/scan/regions': {
		summary: 'The cable networks (cables.xml) or terrestrial regions (terrestrial.xml) to scan, "full" (every channel of the band) first.',
		query: { kind: 'cable | terrestrial' },
		answer: '[{ id, name, transponders }]; 400 other kind',
	},
	'DELETE /api/scan': {
		summary: 'Stop the running scan.',
		answer: '204',
	},

	/* -------------------------------------------------------------- epg */
	'GET /api/epg/now': {
		summary: 'Now and next programme per channel.',
		query: { channels: 'comma-separated channel ids' },
		answer: 'NowNext[]',
		note: 'Channels without EPG are left out.',
	},
	'GET /api/epg/channel/{id}': {
		summary: 'Programmes of one channel in a time range.',
		query: { from: 'Unix s, default now - 1 h', to: 'Unix s, default now + 7 days' },
		answer: 'EpgEvent[]',
	},
	'GET /api/epg/grid': {
		summary: 'Programmes of several channels in a time range.',
		query: { channels: 'comma-separated channel ids', from: 'Unix s, default now', to: 'Unix s, default now + 4 h' },
		answer: '{ [channelId]: EpgEvent[] }',
	},
	'GET /api/epg/search': {
		summary: 'Search programme titles (case-insensitive substring), not yet ended.',
		query: { q: 'search text' },
		answer: 'EpgEvent[] (by start, at most 100)',
	},
	'POST /api/epg/refresh': {
		summary: 'Read the EPG anew (forgets the table versions seen, reopens the filters, loads the XMLTV guides again).',
		answer: '204',
	},
	'GET /api/settings/channels': {
		summary: 'The channel upkeep: lists brought up to date by the EPG background pass.',
		answer: '{ autoUpdate, autoRemove, gone: number of channels no longer found, last?: { at, transponders, added, updated, moved, removed } }',
		note: 'last: the last pass since evod started. Favourites and channels of the user\'s own lists are never removed.',
	},
	'PUT /api/settings/channels': {
		summary: 'Change the channel upkeep; fields left out stay.',
		body: {
			autoUpdate: 'boolean, optional (default true): names, new and moved channels',
			autoRemove: 'boolean, optional (default false): channels no longer found are removed',
		},
		answer: 'as GET',
	},
	'GET /api/settings/epg': {
		summary: 'EPG settings.',
		answer: 'EpgSettings + { background, otherSchedule, xmltv: [{ url, loaded?, channels, events, error? }] }',
		note: 'xmltv: the guides loaded, the playlists\' url-tvg/epgUrl and xmltvUrls.',
	},
	'PUT /api/settings/epg': {
		summary: 'Change EPG settings; fields left out stay.',
		body: {
			sources: '{ dvb, xmltv: boolean }, optional',
			xmltvUrls: 'string[], optional',
			days: 'number, optional',
			updateHours: 'number, optional',
			background: 'boolean, optional',
			otherSchedule: 'boolean, optional',
		},
		answer: 'EpgSettings',
	},

	/* ------------------------------------------------------- recordings */
	'GET /api/recordings': {
		summary: 'The recordings in the recording directory.',
		answer: 'Recording[]',
	},
	'POST /api/recordings/rescan': {
		summary: 'Read the recording directory again.',
		answer: 'Recording[]',
		note: 'Publishes event "recordings".',
	},
	'GET /api/timeshift': {
		summary: 'Timeshift: whether live TV is paused into the buffer.',
		answer: '{ active, channelId?, start? (Unix s), seconds? }',
	},
	'POST /api/timeshift': {
		summary: 'Pause live TV: the live channel is recorded into <timeshiftDir>/timeshift.ts and played from there (kind "timeshift"), paused on the first picture.',
		answer: '{ active, channelId, start, seconds }; 409 no channel, IPTV, no disk space',
		note: 'Play/pause and seek through /api/playback; the playback\'s end (stop, zap) ends the buffer and deletes it.',
	},
	'DELETE /api/timeshift': {
		summary: 'End the timeshift: back to live TV, the buffer deleted.',
		answer: '204',
	},
	'POST /api/recordings/now': {
		summary: 'Record a channel now.',
		body: { channel: 'string, optional: channel id (default: the live channel)', minutes: 'number, optional: length' },
		answer: 'Recording; 409 no channel / already recording it, 500 failed',
		note: 'Without minutes: to the end of the running programme + 10 min, else 2 h. IPTV channels (also the IPTV channel playing) are remuxed to .ts, no tuner needed.',
	},
	'POST /api/recordings/{id}/play': {
		summary: 'Play a recording.',
		body: { start: 'number, optional: start position in seconds (default: resume position)' },
		answer: '204; 404 unknown recording',
	},
	'POST /api/recordings/{id}/stop': {
		summary: 'Stop a running recording.',
		answer: '204; 409 not recording',
		note: 'Publishes event "timers".',
	},
	'DELETE /api/recordings/{id}': {
		summary: 'Delete a recording (stops it if running, ends its playback).',
		answer: '204; 404 unknown recording',
		note: 'Removes the .ts and the side files neutrino/enigma2 write. Publishes event "recordings".',
	},
	'POST /api/recordings/import': {
		summary: 'Take neutrino\'s recording directory.',
		body: IMPORT_MODE,
		answer: '{ mode, dir: string | false }',
		note: 'merge: only when evo\'s directory is gone. dir false: nothing changed.',
	},
	'GET /api/settings/recordings': {
		summary: 'Recording directory and its space.',
		answer: '{ dir, free?, total? } (bytes)',
	},
	'PUT /api/settings/recordings': {
		summary: 'Set the recording directory.',
		body: { dir: 'string: existing directory' },
		answer: '204; 400 not a directory',
		note: 'Rescans; publishes event "recordings".',
	},
	'GET /api/timers': {
		summary: 'The timers, by start.',
		answer: 'Timer[]',
	},
	'POST /api/timers': {
		summary: 'Add a recording or zap timer.',
		body: {
			channelId: 'string, required',
			type: '"record" (default) | "zap"',
			start: 'Unix s',
			end: 'Unix s (missing/not after start: start + 1 h, zap + 1 min)',
			repeat: '"once" (default) | "daily" | "weekdays" | "weekly"',
			title: 'string, optional (default: channel name)',
			eventId: 'string, optional',
		},
		answer: 'Timer; 404 unknown channel, 400 bad type/repeat or already over, 409 overlapping timer of the same kind',
		note: 'Publishes event "timers".',
	},
	'DELETE /api/timers/{id}': {
		summary: 'Delete a timer; a running recording of it stops (the file stays).',
		answer: '204; 404 unknown timer',
		note: 'Publishes event "timers".',
	},

	/* ----------------------------------------------------------- player */
	'GET /api/playback': {
		summary: 'The file or stream playing.',
		answer: 'PlaybackInfo',
	},
	'POST /api/playback/{action}': {
		summary: 'Control file/stream playback. action: play, hdmi, stop, pause, resume, toggle, seek.',
		body: {
			url: 'play: string, required (file path or address)',
			title: 'play: string, optional',
			kind: 'play: "media" (default) | "recording" | "iptv"',
			start: 'play: number, optional, seconds',
			seconds: 'seek: number',
			relative: 'seek: boolean, default true',
		},
		answer: 'play, hdmi: Current; stop: 204; others: PlaybackInfo; 409 nothing playing',
		note: 'hdmi shows the HDMI input of the box (feature "hdmi-in", else 404) as a playback of kind "hdmi", without position, pause and tracks; stop goes back to live TV. stop without playback stops the live decoders. seek resumes a paused playback.',
	},
	'PUT /api/playback/audio': {
		summary: 'Select an audio track of the playback.',
		body: { track: 'number: track id' },
		answer: '204; 409 not switchable',
	},
	'POST /api/video/window': {
		summary: 'Scale the video into a rectangle of the page, or back to full screen.',
		body: {
			x: 'number', y: 'number', width: 'number', height: 'number',
			page_width: 'number, default 1280', page_height: 'number, default 720',
			full: 'boolean: full screen (also when width is missing)',
		},
		answer: '204',
		note: 'Page pixels are mapped onto the 720x576 decoder plane.',
	},
	'GET /api/volume': {
		summary: 'Volume and mute.',
		answer: '{ volume, muted }',
	},
	'PUT /api/volume': {
		summary: 'Set volume and/or mute.',
		body: { volume: 'number 0-100, optional', muted: 'boolean, optional' },
		answer: '{ volume, muted }',
		note: 'Saved; publishes event "volume".',
	},
	'GET /api/hbbtv': {
		summary: 'State of the HbbTV browser\'s video playback.',
		answer: '{ state: "idle" | "playing" | "paused" | "ended" | "error", position, duration, error? } (ms)',
	},
	'POST /api/hbbtv/{action}': {
		summary: 'Video playback for the HbbTV browser. action: play, stop, pause, resume, seek, window.',
		body: {
			url: 'play: http(s) address, required',
			start: 'play: ms, optional',
			position: 'seek: ms, absolute',
			'x, y, width, height, page_width, page_height': 'window: rectangle in page pixels; none or ~ the whole page: full screen',
		},
		answer: '204; 400 bad url, 500 playback failed, 404 unknown action',
		note: 'pause/resume/seek do nothing (204) unless HbbTV playback runs. stop returns the video to full screen.',
	},

	/* ------------------------------------------------------------ media */
	'GET /api/media': {
		summary: 'Browse mounted media (/media/*, /mnt/*; not the box\'s flash).',
		query: { path: 'directory; empty: the media roots' },
		answer: '{ path, parent?, entries: MediaEntry[] }; 404 not on a medium',
	},
	'POST /api/media/play': {
		summary: 'Play a video or audio file from a medium.',
		body: { path: 'string, required', start: 'number, optional, seconds (default: last position)' },
		answer: '204; 404 no file, 415 not playable',
	},

	/* -------------------------------------------------------- multiboot */
	'GET /api/multiboot': {
		summary: 'The images in the box\'s boot slots, the running one and the next.',
		answer: 'MultibootStatus {current, next, mode?, nextMode?, slots [{number, empty, name, version, date?, modes}]}',
		note: 'current, next: slot number, 0 = none of them. mode: boxmode of the running system, nextMode of the next start (hd51, h7, bre2ze4k). modes: boxmodes to choose from, empty without a choice.',
	},
	'POST /api/multiboot/select': {
		summary: 'Choose the slot that starts next (writes STARTUP on the boot partition).',
		body: { slot: 'number, required', mode: '"1" | "12", optional: boxmode; without it the running one' },
		answer: 'MultibootStatus; 400 bad-value, 404 no-slot, 409 empty (no image in it), 500 io, no-boot-partition',
		note: 'Does not restart: POST /api/system/reboot. A STARTUP file made for the boxmode is taken as it is, else the slot\'s line is changed for it, as enigma2 and neutrino do.',
	},

	/* ------------------------------------------------------- listupdate */
	'GET /api/listupdate': {
		summary: 'Ready-made channel lists per satellite from the net: what there is, chosen and installed.',
		answer: 'ListUpdateStatus {source, mode, checked, busy "" | "check" | "install", date?, error?, result? {added, updated, removed, listsAdded}, positions [{id, position?, selected, installed?, date?, update}]}',
		note: 'Looks at the repository (GitHub, horsti58/lua-data) in the background when that was over an hour ago. update: other lists there than the installed ones. Event "listupdate" on every change.',
	},
	'PUT /api/listupdate': {
		summary: 'Choose the satellites and what happens to the channels there are.',
		body: {
			positions: 'string[], optional: ids of positions, e.g. "19.2E"',
			mode: '"merge" | "replace", optional: add to evo\'s lists, or in place of the chosen satellites\' channels',
		},
		answer: 'ListUpdateStatus; 400 bad-value',
		note: 'Saved in listupdate.json. Without a choice: the satellites evo has channels of. replace keeps favourites and the user\'s own lists with their channels.',
	},
	'POST /api/listupdate/check': {
		summary: 'Look at the repository again.',
		answer: 'ListUpdateStatus',
	},
	'POST /api/listupdate/install': {
		summary: 'Load the lists of the chosen satellites and put them into evo\'s.',
		answer: 'ListUpdateStatus; 400 nothing-chosen, 409 busy',
		note: 'Runs in the background, see busy and result; also publishes event "channels".',
	},

	/* ---------------------------------------------------------- waiputv */
	'GET /api/waiputv': {
		summary: 'waipu.tv: login state, channels, guide and settings.',
		answer: 'WaipuStatus',
		note: 'User name, password and tokens are never in the answer (hasUser, hasPassword, loggedIn). pairing {code, url, link?, expires}: a code login waits for its confirmation at url; link is the address with the code in it, for a QR code. cdm: the Widevine module (CDM) is on the box, no device file needed. busy "channels" | "epg" with done/total while loading. Event "waiputv" on every change.',
	},
	'PUT /api/waiputv': {
		summary: 'waipu.tv settings, or a login with user and password.',
		body: {
			user: 'string, optional ("" removes it)',
			password: 'string, optional ("" removes it)',
			wvDevice: 'string, optional: absolute path of the Widevine device file (.wvd), used when the box has no Widevine module; "" none',
			epg: 'boolean, optional: load the guide from waipu.tv once a day',
			favoritesOnly: 'boolean, optional: the guide of the favourites only (8 days, else 4 days of all)',
			epgDetails: 'boolean, optional: detailed texts (one request per programme)',
		},
		answer: 'WaipuStatus; 400 bad-value',
		note: 'Saved in waiputv.json, the login in waiputv.secret.json (mode 600). A new user or password drops the old login and loads the channels.',
	},
	'POST /api/waiputv/login': {
		summary: 'Log in with a code: asks waipu.tv for one, to be confirmed there.',
		answer: 'WaipuStatus with pairing {code, url, link?, expires}; 502 waipu.tv not reachable',
		note: 'The box asks every few seconds whether it was confirmed; then loggedIn is true and the channels are loaded.',
	},
	'DELETE /api/waiputv/login': {
		summary: 'Log out of waipu.tv, or stop waiting for a code.',
		query: { pairing: '"true": only stops waiting for the code' },
		answer: 'WaipuStatus',
		note: 'Logging out deletes login, channels and guide from the box.',
	},
	'POST /api/waiputv/refresh': {
		summary: 'Load the channel list or the guide again.',
		body: { what: '"channels" | "epg", required' },
		answer: 'WaipuStatus; 409 no-login, epg-off',
		note: 'Runs in the background, see busy.',
	},

	/* ------------------------------------------------------- tunershare */
	'GET /api/tunershare': {
		summary: 'Tuner sharing: this box, its tuners and which it offers, the boxes in the LAN (heartbeat), paired boxes, boxes that use this one, pairing requests.',
		answer: 'TunerShareStatus',
		note: 'Boxes announce themselves by UDP broadcast on port 8095 every 5 s and are gone after 15 s without one (online: false; unpaired ones leave the list after three days of silence or a restart); only private IPv4 addresses (LAN). Tokens and PINs are never in the answer. Per box (and client) system ("evo", "neutrino"), protocol (the version both speak: the lower v while not below either vmin; 0 none) and features (its abilities beyond the base; used only when both have one). Name, address and system of paired boxes and clients are kept as last heard, so they are there while a box is offline (a client not heard since pairing: address from pairing, no system). paired: this box may use its tuners; client: it may use those of this box (boxes has both kinds). running: offline, but its address is online with another id; the system of that one (evo and neutrino on one box have an id each, as has a box after a reset). Without a common version: compatible: false and update: "this" | "other" (which box needs an update), neither used nor paired (pair: 409 incompatible). The protocol: docs/features/tunershare.md.',
	},
	'PUT /api/tunershare': {
		summary: 'Tuner sharing settings.',
		body: {
			share: 'boolean, optional: offer tuners to paired boxes',
			use: 'boolean, optional: use the tuners of paired boxes (only when no own tuner fits)',
			offer: 'number[], optional: the tuners (index) offered',
			name: 'string, optional: the name the other boxes see (default: host name)',
		},
		answer: 'TunerShareStatus',
		note: 'Saved (tunershare.json); announced at once.',
	},
	'POST /api/tunershare/boxes/{id}/pair': {
		summary: 'Ask box id to pair: it shows a six-digit PIN on its TV (event "message", for as long as the PIN is valid, 2 min).',
		answer: 'TunerShareStatus (the box with pinWanted); 404 not in the LAN, 409 refused (sharing off there, ...)',
	},
	'POST /api/tunershare/boxes/{id}/pin': {
		summary: 'Finish pairing with the PIN the other box shows.',
		body: { pin: 'string, required: six digits' },
		answer: 'TunerShareStatus; 400 not six digits, 403 wrong or expired PIN (three tries, two minutes), 404 not in the LAN',
		note: 'The other box creates an API token "Tuner-Sharing: <name>" (its token list); this box keeps it in tunershare.secret.json and uses it for the leases.',
	},
	'PUT /api/tunershare/boxes/{id}': {
		summary: 'Use a paired box\'s tuners or not.',
		body: { use: 'boolean' },
		answer: 'TunerShareStatus; 404 not paired',
	},
	'DELETE /api/tunershare/boxes/{id}': {
		summary: 'Forget a paired box (its token is deleted here).',
		answer: '204; 404 not paired',
	},
	'DELETE /api/tunershare/clients/{id}': {
		summary: 'Revoke a box that uses this one: its API token goes, its streams end.',
		answer: '204; 404 unknown box',
	},
	'POST /api/tunershare/lease': {
		summary: 'For another box (with its token): reserve and tune one of the offered tuners.',
		body: {
			from: 'string, required: the asking box\'s id (paired)',
			v: 'number, optional: the protocol version both speak (default 1); outside this box\'s range 409 incompatible',
			name: 'string, optional: its name',
			tuner: 'number, optional: the tuner wanted (another offered one when that one is busy)',
			tp: 'object, required: transponder {delivery S|S2|C|T|T2, position, frequency, symbolRate, polarization H|V|L|R, modulation, fec, inversion, bandwidth, onid, tsid}',
			channel: 'string, optional: channel id; when this box knows it, its own tuning data is used',
		},
		answer: '201 { lease, key, tuner, stream }; 403 sharing off / not paired, 409 no tuner free or no lock',
		note: 'Below everything this box does itself: live TV, a recording or picture in picture take the tuner back (internal event "share-lost"). The TS comes over TCP (port stream): "STREAM {lease, key}", then "PIDS <pid> ..." lines from the other box; the tuner is free again when that connection closes, or after 10 s when it is not opened.',
	},
	'DELETE /api/tunershare/lease/{id}': {
		summary: 'End a lease (its stream closes, the tuner is free).',
		answer: '204; 404 unknown lease',
	},

	/* -------------------------------------------------------------- pip */
	'GET /api/pip': {
		summary: 'Picture in picture state.',
		answer: 'PipState',
	},
	'POST /api/pip': {
		summary: 'Start picture in picture.',
		body: { channel: 'string, optional: channel id (default: the live channel)' },
		answer: 'PipState; 404 not found, 400 unsupported, 409 other problems (tuner taken, ...)',
	},
	'PUT /api/pip': {
		summary: 'Set the PiP window\'s position and size.',
		body: { position: 'PipPosition, optional', size: 'PipSize, optional' },
		answer: 'PipState; 400 invalid',
		note: 'Saved; publishes event "pip".',
	},
	'DELETE /api/pip': {
		summary: 'Stop picture in picture.',
		answer: 'PipState',
	},
	'POST /api/pip/swap': {
		summary: 'Swap: live TV goes to the PiP channel, the PiP shows the former live channel.',
		answer: 'PipState; 409 PiP off',
		note: 'The zap itself is asynchronous (internal event "zap-request").',
	},

	/* ------------------------------------------------------------- iptv */
	'GET /api/iptv/playlists': {
		summary: 'IPTV playlists.',
		answer: 'Playlist[]',
	},
	'POST /api/iptv/playlists': {
		summary: 'Add a playlist; it is loaded in the background.',
		body: {
			kind: '"url" (default) | "file"',
			location: 'string, required: http(s) address or absolute path',
			name: 'string, optional (default: file name)',
			epgUrl: 'string, optional: XMLTV address',
			autoUpdate: '"off" (default) | "start" | "daily"',
		},
		answer: 'Playlist (status "updating"); 400 invalid',
		note: 'Progress via event "playlist".',
	},
	'PUT /api/iptv/playlists/{id}': {
		summary: 'Change a playlist; reloaded when kind or location changes.',
		body: { '(object)': 'PlaylistInput; location required, epgUrl left out is cleared' },
		answer: 'Playlist; 400 invalid, 404 unknown',
	},
	'DELETE /api/iptv/playlists/{id}': {
		summary: 'Remove a playlist and its channels.',
		answer: '204; 404 unknown',
	},
	'POST /api/iptv/playlists/{id}/refresh': {
		summary: 'Load a playlist again (queued).',
		answer: 'Playlist; 404 unknown',
	},
	'GET /api/iptv/playlists/{id}/channels': {
		summary: 'Channels of a playlist.',
		answer: 'Channel[]; 404 unknown',
	},

	/* ---------------------------------------------------------- storage */
	'GET /api/settings/storage': {
		summary: 'The directory for guide, logos and film information.',
		answer: 'StorageSettings { dir, available, options: { path, name }[], parts: { name, title, path, size }[] }',
		note: 'dir "": the box\'s flash. available false: its medium was missing at start, the flash is used meanwhile.',
	},
	'PUT /api/settings/storage': {
		summary: 'Choose that directory; the files move along before the answer.',
		body: { dir: 'string: "" the flash, or a directory below /media or /mnt, e.g. /media/sda1/evo (epg/, logos/ and metadata/ in it)' },
		answer: 'StorageSettings; 400 bad-value, 409 not-mounted, 500 not-moved (all as before)',
		note: 'Publishes event "storage".',
	},

	/* ------------------------------------------------------------ logos */
	'GET /api/logos': {
		summary: 'Logo directories and file counts.',
		answer: '{ dirs: { path, kind, files }[], logos }',
	},
	'POST /api/logos/rescan': {
		summary: 'Read the logo directories again.',
		answer: '{ dirs, logos }',
		note: 'Publishes event "logos".',
	},
	'POST /api/logos/import': {
		summary: 'Take neutrino\'s logo directory (logo_hdd_dir).',
		body: IMPORT_MODE,
		answer: '{ mode, dir, added, dirs }',
		note: 'merge adds it to the directories, overwrite makes it the only one. Publishes event "logos".',
	},

	/* --------------------------------------------------------- metadata */
	'GET /api/meta': {
		summary: 'Best TMDB/TVDB match for a programme, recording or file.',
		query: {
			title: 'string', subtitle: 'string, optional', year: 'number, optional', kind: '"movie" | "series", optional',
			eventId: 'optional', channelId: 'optional', recordingId: 'optional', path: 'optional',
		},
		answer: 'MetaInfo | null',
		note: 'null also when both providers are off. Image URLs point at /api/meta/image/.',
	},
	'GET /api/meta/search': {
		summary: 'Candidate matches, to pin one.',
		query: { title: 'string', '(others)': 'as GET /api/meta' },
		answer: 'MetaInfo[]; 502 provider error',
	},
	'PUT /api/meta/pin': {
		summary: 'Pin a match to a recording or file, or remove the pin.',
		body: {
			recordingId: 'string (or path)',
			path: 'string (or recordingId)',
			match: '{ provider, id } to pin; anything else removes the pin',
			subtitle: 'string, optional: for the episode',
		},
		answer: 'MetaInfo (match "pinned") | null; 400 no target, 502 provider error',
	},
	'GET /api/meta/image/{name}': {
		summary: 'A cached image (name img-...).',
		answer: 'image (jpeg/png); 404',
	},
	'DELETE /api/meta/cache': {
		summary: 'Empty the image/metadata cache.',
		answer: '204',
	},
	'POST /api/meta/test/{provider}': {
		summary: 'Check the stored key against a provider (tmdb | tvdb).',
		answer: 'MetaProviderSettings; 404 unknown provider',
		note: 'Stores the status ok / invalid-key / unreachable.',
	},
	'POST /api/meta/import': {
		summary: 'Take the TMDB key from neutrino.conf.',
		body: IMPORT_MODE,
		answer: '{ mode, key: boolean }',
	},
	'GET /api/settings/meta': {
		summary: 'Metadata settings (keys never come back out).',
		answer: 'MetaSettings',
	},
	'PUT /api/settings/meta': {
		summary: 'Change metadata settings; fields left out stay.',
		body: { '(object)': 'MetaSettingsInput: tmdb { enabled, apiKey }, tvdb { enabled, apiKey, pin }, language, seriesProvider, autoRecordings, showInEpg, cacheDays (1..3650)' },
		answer: 'MetaSettings; 400 bad-value',
		note: 'Expired answers and images no longer used are deleted once a day and after a change of cacheDays. Keys and PIN are stored as secrets; a new key clears the provider status.',
	},

	/* ---------------------------------------------------------- network */
	'GET /api/network': {
		summary: 'Network settings of the default interface.',
		answer: 'NetworkConfig',
	},
	'PUT /api/network': {
		summary: 'Change the network settings.',
		body: {
			interface: 'string, optional (default: the default interface)',
			dhcp: 'boolean, optional: left out, the address settings stay as they are',
			address: 'static: IPv4, required',
			netmask: 'static: IPv4, required',
			gateway: 'static: IPv4, optional',
			dns: 'static: IPv4[], optional',
			hostname: 'string, optional: letters, digits, - and .',
		},
		answer: 'NetworkConfig (the new values); 400 invalid',
		note: 'Writes /etc/network/interfaces (and resolv.conf, hostname); restarts the interface 1 s after answering when the address settings changed. Without dhcp only the hostname is applied.',
	},

	/* ----------------------------------------------------------- system */
	'GET /api/system': {
		summary: 'Box info: model, version, uptime, load, memory, storage, update, standby.',
		answer: 'SystemInfo',
	},
	/* -------------------------------------------------------------- cec */
	'GET /api/cec': {
		summary: 'HDMI-CEC state: the box on the bus, the television.',
		answer: '{ enabled, device: "/dev/cec0" | "/dev/hdmi_cec", physicalAddress: "1.0.0.0" | "", logicalAddress: number | null, tv: "on" | "standby" | "unknown", activeSource, audio?: { volume, muted } }',
	},
	'GET /api/settings/stbproc': {
		summary: "The box's picture and sound settings in /proc/stb (module stbproc); only those its driver has.",
		answer: '{ items: [{ id, group: "video" | "audio" | "enhance", label (German), kind: "choice" | "range", value, default, changed, choices?: [{ value, label }], min?, max?, step?, unit? }] }',
		note: 'default: what neutrino writes at its start (aspect, policy, zapmode, colorimetry, brightness, contrast, saturation, hue, ac3, dts; neutrino\'s defaults; written at every start, the changed value if there is one), for the rest what /proc/stb held before the first change.',
	},
	'PUT /api/settings/stbproc': {
		summary: 'Change settings in /proc/stb; written at once and again at every start.',
		body: {
			'<id>': 'a value of its choices or within min..max; null: back to its default',
			reset: 'true: every changed entry back to its default',
		},
		answer: '{ items } as GET; 400 bad-value, 404 unknown',
	},
	'GET /api/settings/cec': {
		summary: 'HDMI-CEC settings.',
		answer: 'CecSettings { enabled, tvOn, tvOff, followTv, volume: "box" | "tv" | "amp" }',
	},
	'PUT /api/settings/cec': {
		summary: 'Change the HDMI-CEC settings; fields left out stay.',
		body: {
			enabled: 'boolean: the box on the bus (a playback device named evo) or not',
			tvOn: 'boolean: the box wakes → the television on and to its input',
			tvOff: 'boolean: the box to standby → the television too, unless it shows another source',
			followTv: 'boolean: the television off → standby; switched to the box or its power key → the box on',
			volume: '"box" | "tv" | "amp": where the interface sends its volume keys',
		},
		answer: 'CecSettings; 400 bad volume',
		note: 'Publishes event "cec".',
	},
	'POST /api/cec/tv/{action}': {
		summary: 'The television: action on (on and to the box) or standby.',
		answer: '204; 409 CEC off, 404 unknown action',
	},
	'POST /api/cec/volume/{action}': {
		summary: 'Volume key to the television or AV receiver (setting volume). action: up, down, mute.',
		answer: '204; 409 CEC off, 404 unknown action',
	},
	'GET /api/system/sleep': {
		summary: 'The sleep timer.',
		answer: '{ at: Unix s | null }',
	},
	'POST /api/system/sleep': {
		summary: 'Set or end the sleep timer: standby at a time.',
		body: { at: 'Unix s, within 24 h', minutes: 'from now (instead of at)', off: 'true: end it' },
		answer: '{ at }; 400 no or bad time, 409 already in standby',
		note: 'Event "sleep" {at} on a change, {at, warn: true} a minute before. Any standby ends it.',
	},
	'POST /api/system/{action}': {
		summary: 'Power actions. action: standby, wakeup, update, restart-ui, reboot, shutdown, neutrino.',
		answer: '204; 409 not under start_evo / no update, 404 unknown action',
		note: 'restart-ui, reboot, shutdown, neutrino are carried out by start_evo. update hands over to the update module. Port 80 allows standby, wakeup, restart-ui, reboot, shutdown.',
	},
	'GET /api/settings/system': {
		summary: 'System settings (language, time zone, video, audio, subtitles, OSD times).',
		answer: 'SystemSettings',
	},
	'PUT /api/settings/system': {
		summary: 'Change system settings; fields left out stay.',
		body: {
			'language, timezone, resolution, aspect, aspectMode, audioDigital, audioLanguage, subtitleLanguage': 'string, optional',
			'infobarSeconds, zapDigitsSeconds': 'number, optional',
			'timeFromBroadcast, autoFrameRate, preferAc3': 'boolean, optional',
		},
		answer: 'SystemSettings',
		note: 'autoFrameRate (default false): during playback the output follows the video frame rate (24 -> p24, 30/60 -> 60 Hz, 25/50 -> 50 Hz) in modes the TV reports, without confirmation; back at the end. audioLanguage: "deu", "eng", ... or "orig"; preferAc3 (default false): the AC3 or E-AC3 track of that language before the others; live TV follows both at once, playbacks preferAc3 at their next start. resolution: "auto" or a mode of "resolutions" in the answer (driver names: "1080p50", "1080p" = 60 Hz, "2160p24"; tv: the TV reports it over HDMI). A changed resolution must be confirmed within 30 s, else the mode before comes back. Publishes event "videomode".',
	},
	'POST /api/settings/system/resolution/{action}': {
		summary: 'Confirm or revert a changed resolution. action: confirm, revert.',
		answer: 'SystemSettings; 409 nothing pending',
		note: 'Publishes event "videomode".',
	},

	/* ------------------------------------------------------- frontpanel */
	'GET /api/settings/frontpanel': {
		summary: 'Front panel display settings.',
		answer: '{ model, kind: "text" | "color", width (characters or pixels), height (color), text (text: what it shows now), mode, brightness, standbyBrightness }',
	},
	'PUT /api/settings/frontpanel': {
		summary: 'Change front panel settings; fields left out stay.',
		body: { mode: '"name" | "number" | "clock", optional', brightness: 'number 0-15, optional', standbyBrightness: 'number 0-15, optional' },
		answer: '{ model, kind: "text" | "color", width (characters or pixels), height (color), text (text: what it shows now), mode, brightness, standbyBrightness }',
	},

	'POST /api/frontpanel/show': {
		summary: 'What a text display shows: the clock or the channel.',
		body: { what: '"clock" | "channel", required' },
		answer: '{}; 400 bad-value',
		note: 'From the TV interface: the clock after 5 s of live TV without a key (not in a menu), the channel on the next one. A long name is shown to its end first; a zap or the volume brings the channel back. No effect on a colour display.',
	},
	'GET /api/frontpanel/image': {
		summary: 'What a colour front display shows, as a PNG.',
		answer: 'image/png; 404 on a text display',
	},

	/* ------------------------------------------------------------ theme */
	'GET /api/settings/theme': {
		summary: 'Colour theme, text/title sizes and the themes available.',
		answer: 'ThemeSettings',
	},
	'PUT /api/settings/theme': {
		summary: 'Choose a theme and/or the size modifiers.',
		body: { theme: 'string, optional', text: 'number, optional (percent, within limits)', titles: 'number, optional' },
		answer: 'ThemeSettings; 400 unknown theme or bad size',
		note: 'Sizes are stored per theme. Publishes event "theme".',
	},

	/* ---------------------------------------------------------- weather */
	'GET /api/weather': {
		summary: 'Current weather.',
		answer: 'Weather | null',
	},
	'GET /api/settings/weather': {
		summary: 'Weather place and provider.',
		answer: '{ city, latitude?, longitude?, from, provider: "open-meteo" | "openweathermap", hasKey }',
	},
	'PUT /api/settings/weather': {
		summary: 'Set the weather place.',
		body: {
			latitude: 'number, with longitude: take these',
			longitude: 'number',
			city: 'string: name (looked up when no coordinates are given)',
			disabled: 'boolean: no weather',
			apiKey: 'string, optional: openweathermap key',
		},
		answer: '{ city }; 404 unknown place, 502 lookup failed',
		note: 'Nothing given: back to neutrino\'s place. Fetches the weather anew.',
	},
	'POST /api/weather/import': {
		summary: 'Take place and key from neutrino.conf.',
		body: IMPORT_MODE,
		answer: '{ mode, place: boolean, key: boolean }',
	},

	/* ----------------------------------------------------------- update */
	'GET /api/update': {
		summary: 'Software update status.',
		answer: '{ available, version?, description?, installed, state, error? }',
	},
	'POST /api/update/check': {
		summary: 'Look for an update (in the background).',
		answer: '{ available, version?, description?, installed, state, error? }',
	},
	'POST /api/update/install': {
		summary: 'Install the update found.',
		answer: '{ available, ... }; 409 no update',
	},

	/* ----------------------------------------------------------- ca */
	'GET /api/ca/status': {
		summary: 'Descrambling of the live channel.',
		answer: '{ channelId, ca: CaInfo | null }',
	},
	'GET /api/ca/softcams': {
		summary: 'Installed softcams.',
		answer: 'Softcam[]',
	},
	'POST /api/ca/softcams/{id}/{action}': {
		summary: 'Control a softcam. action: start, stop, restart, activate.',
		answer: 'Softcam[]; 404 not installed, 400 unknown action',
		note: 'activate: the only one started at boot, the others are stopped.',
	},
	'GET /api/ca/ci': {
		summary: 'CI slots: the CAM (name, CAIDs, ready), the live channel it descrambles, its open menu or question.',
		answer: 'CiSlot[] ({ slot, present, ready, name?, caids?, routed?, mmi? })',
		note: 'EN 50221 without CI+. Event "ci" {slots} on each change, also when the CAM opens a menu by itself.',
	},
	'POST /api/ca/ci/{slot}/menu': {
		summary: 'Open the CAM\'s main menu (application info enter_menu).',
		answer: 'CiSlot[]; 409 no ready CAM, 404 no such slot',
	},
	'POST /api/ca/ci/{slot}/answer': {
		summary: 'Answer the open menu or list.',
		body: { choice: 'number: 1…n an entry, 0 back' },
		answer: 'CiSlot[]',
	},
	'POST /api/ca/ci/{slot}/enquiry': {
		summary: 'Answer the CAM\'s question (a PIN, …).',
		body: { text: 'string', cancel: 'boolean, optional: cancel instead' },
		answer: 'CiSlot[]',
	},
	'POST /api/ca/ci/{slot}/close': {
		summary: 'Close the CAM\'s menu.',
		answer: 'CiSlot[]',
	},
	'POST /api/ca/ci/{slot}/reset': {
		summary: 'Reset the slot (the CAM starts anew).',
		answer: 'CiSlot[]',
	},
	'GET /api/settings/ci': {
		summary: 'When live TV is descrambled through the CAM.',
		answer: '{ mode: "auto" | "always" | "off" }',
		note: 'auto: channels with one of the CAM\'s CAIDs; always: every scrambled channel; the tuner\'s stream is then led through the slot (/proc/stb/tsmux).',
	},
	'PUT /api/settings/ci': {
		summary: 'Change the CI mode.',
		body: { mode: '"auto" | "always" | "off"' },
		answer: '{ mode }',
	},

	/* -------------------------------------------------------------- ait */
	'GET /api/ait': {
		summary: 'HbbTV applications of the live channel (AIT).',
		answer: 'AitState',
	},

	/* ------------------------------------------------------------- help */
	'GET /api/help': {
		summary: 'Help texts for the HELP key.',
		query: { lang: 'language, default "de" (missing topics from German)' },
		answer: 'HelpTexts',
	},

	/* ------------------------------------------------------------ webif */
	'POST /api/webif/key': {
		summary: 'Press a remote control key.',
		body: { code: 'number, required: Linux input key code', hold: 'number, optional: ms held, 0-5000' },
		answer: '204; 400 bad key',
	},
	'POST /api/webif/message': {
		summary: 'Show a message on the TV.',
		body: { text: 'string, required, up to 500 characters' },
		answer: '204',
		note: 'Publishes event "message".',
	},
	'GET /api/webif/screenshot': {
		summary: 'Screenshot of the TV picture with OSD (evo-grab).',
		answer: 'image/png',
	},
};

/** grouping on the page: module name -> heading */
export const GROUPS: Record<string, string> = {
	core: 'Core',
	cec: 'HDMI-CEC',
	channels: 'Channels',
	dvb: 'DVB, tuners & scan',
	epg: 'EPG',
	recordings: 'Recordings & timers',
	player: 'Playback & volume',
	media: 'Media files',
	pip: 'Picture in picture',
	listupdate: 'Channel lists from the net',
	multiboot: 'Multiboot',
	waiputv: 'waipu.tv',
	tunershare: 'Tuner sharing',
	iptv: 'IPTV',
	logos: 'Logos',
	metadata: 'Metadata',
	storage: 'Storage',
	network: 'Network',
	system: 'System',
	frontpanel: 'Front panel',
	theme: 'Theme',
	weather: 'Weather',
	update: 'Software update',
	'ca-softcam': 'Softcams',
	'ca-ci': 'CI',
	ait: 'HbbTV (AIT)',
	help: 'Help',
	webif: 'Web interface',
};
