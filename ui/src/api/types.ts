/* The data evod answers (docs/API.md). Times are Unix seconds. */

export type Source = 'sat' | 'cable' | 'terrestrial' | 'iptv';

export interface Channel {
	id: string;
	number: number;
	name: string;
	source: Source;
	radio: boolean;
	logo?: string;
	provider?: string;
	hd?: boolean;
	uhd?: boolean;
	encrypted?: boolean;
	/** its transponder has not carried it for a week and more */
	gone?: boolean;
	/** orbital position for sat, e.g. "19.2°E" */
	position?: string;
	/** IPTV: playlist, group-title, tvg-id */
	playlistId?: string;
	group?: string;
	tvgId?: string;
	url?: string;
}

/** live TV's modes: DVB TV, DVB radio, the IPTV playlists */
export type ListMode = 'tv' | 'radio' | 'iptv';

export type BouquetKind = 'favorites' | 'user' | 'provider' | 'iptv' | 'all';

export interface Bouquet {
	id: string;
	name: string;
	kind: BouquetKind;
	source?: Source;
	radio: boolean;
	count: number;
}

export interface EpgEvent {
	id: string;
	channelId: string;
	start: number;
	duration: number;
	title: string;
	subtitle?: string;
	description?: string;
	genre?: string;
	/** parental rating, years */
	rating?: number;
}

export interface NowNext {
	channelId: string;
	now?: EpgEvent;
	next?: EpgEvent;
}

export interface Signal {
	locked: boolean;
	/** percent */
	strength: number;
	snr: number;
	ber: number;
}

export type PlayState = 'live' | 'iptv' | 'recording' | 'media' | 'none' | 'timeshift';

/** a file or stream that plays (player module, libeplayer3); seconds */
export interface PlaybackInfo {
	active: boolean;
	kind?: 'recording' | 'media' | 'iptv' | 'timeshift' | 'hdmi';
	title?: string;
	/** recording id or path, as the caller gave it */
	ref?: string;
	paused?: boolean;
	position?: number;
	/** 0: unknown (live stream) */
	duration?: number;
}

/** live TV paused and played delayed from a buffer on the disk */
export interface TimeshiftState {
	active: boolean;
	channelId?: string;
	/** Unix time the buffer began */
	start?: number;
	seconds?: number;
}

export interface Current {
	channel: Channel | null;
	state: PlayState;
	/** a problem with the picture: no signal, scrambled, stream error */
	problem?: 'no-signal' | 'scrambled' | 'stream-error' | 'no-tuner';
	/** POST /api/zap: why the channel does not play (with problem) */
	message?: string;
	tuner?: number;
	/** live TV comes through another box's tuner (tuner sharing) */
	remoteTuner?: { box: string; tuner: number };
	/** no size before the decoder has a picture (event video follows) */
	video?: { width?: number; height?: number; fps?: number; codec?: string };
	audio?: { tracks: AudioTrack[]; selected: number };
	subtitles?: { tracks: { id: number; language: string }[]; selected: number };
	/** scrambled channels: what the softcam / CI module reported */
	ca?: CaInfo;
	/** state recording / media / iptv from a file or stream */
	playback?: PlaybackInfo;
	/** HbbTV applications the live channel signals (module ait) */
	hbbtv?: AitApp[];
	/** the list the TV zapped from (POST /api/zap bouquet) */
	bouquet?: string;
}

/** an HbbTV application from the channel's AIT (module ait) */
export interface AitApp {
	orgId: string;
	appId: number;
	name: string;
	/** names per language (ISO 639) */
	names: Record<string, string>;
	url: string;
	/** autostart: the channel's start application; present: may be started */
	control: 'autostart' | 'present';
	profile: number;
	version: string;
	visibility: number;
	priority: number;
	boundaries: string[];
}

/** a colour theme (module theme); colors: background, surface, accent, second accent */
export interface ThemeInfo {
	id: string;
	title: string;
	hint: string;
	colors: string[];
}

/** module cec: HDMI-CEC with the television (GET|PUT /settings/cec) */
/** a picture or sound setting of the box's driver in /proc/stb (module stbproc) */
export interface StbProcItem {
	id: string;
	group: 'video' | 'audio' | 'enhance';
	/** German, the interface translates it */
	label: string;
	kind: 'choice' | 'range';
	value: string | number;
	/** what /proc/stb held before the first change (reset goes back to it) */
	default: string | number;
	changed: boolean;
	choices?: { value: string; label: string }[];
	min?: number;
	max?: number;
	step?: number;
	unit?: string;
}

export interface StbProcSettings {
	items: StbProcItem[];
}

export interface CecSettings {
	enabled: boolean;
	/** the television on and to the box's input when the box wakes */
	tvOn: boolean;
	/** the television to standby with the box */
	tvOff: boolean;
	/** the box follows the television (off, switched to the box, its power key) */
	followTv: boolean;
	/** where the volume keys go */
	volume: 'box' | 'tv' | 'amp';
}

/** the chosen theme and its size modifiers (percent of the theme's sizes:
 *  text = small steps, titles = large steps) */
export interface ThemeSettings {
	theme: string;
	text: number;
	titles: number;
	limits: { min: number; max: number; step: number };
	themes: ThemeInfo[];
}

/** PUT /settings/theme: text and titles apply to the theme after the change */
export interface ThemeChange {
	theme?: string;
	text?: number;
	titles?: number;
}

/** the AIT of the live channel (GET /ait, event ait); apps empty: none */
export interface AitState {
	channelId: string;
	name?: string;
	pid?: number;
	apps: AitApp[];
	/** URL of the start application */
	autostart: string | null;
}

export interface CaInfo {
	/** CA systems the channel signals, e.g. ['0x1830', '0x09C4'] */
	caids: string[];
	/** who descrambles: softcam name, 'CI 1', or none yet */
	via?: string;
	state: 'waiting' | 'descrambling' | 'failed';
	/** from ECM_INFO */
	ecm?: { caid: string; pid: string; provider?: string; system?: string; reader?: string; from?: string; hops?: number; ms?: number };
}

export interface Softcam {
	id: string;
	name: string;
	version?: string;
	running: boolean;
	active: boolean;
	/** connected to evod over camd.socket */
	connected: boolean;
	webif?: string;
}

/** what a CAM shows (EN 50221 MMI): a menu or list, or a question */
export type CiMmi =
	| { type: 'menu' | 'list'; title: string; subtitle: string; bottom: string; items: string[] }
	| { type: 'enquiry'; text: string; blind: boolean; length: number };

export interface CiSlot {
	slot: number;
	present: boolean;
	name?: string;
	ready: boolean;
	ciPlus?: boolean;
	/** the CAM's CA systems ("0500", …) */
	caids?: string[];
	/** the live channel it descrambles */
	routed?: string;
	/** a menu or question of the CAM, open now */
	mmi?: CiMmi;
}

export interface CiSettings {
	/** auto: channels with one of the CAM's CAIDs; always: every scrambled one; off */
	mode: 'auto' | 'always' | 'off';
}

export interface AudioTrack {
	id: number;
	language: string;
	codec: string;
}

export interface Recording {
	id: string;
	title: string;
	subtitle?: string;
	channelName: string;
	channelId?: string;
	start: number;
	duration: number;
	/** bytes */
	size: number;
	description?: string;
	/** resume position, seconds; 0 = unseen */
	position: number;
	recording?: boolean;
}

export type TimerRepeat = 'once' | 'daily' | 'weekdays' | 'weekly';

export interface Timer {
	id: string;
	type: 'record' | 'zap';
	channelId: string;
	channelName: string;
	eventId?: string;
	title: string;
	start: number;
	end: number;
	repeat: TimerRepeat;
	state: 'scheduled' | 'running' | 'done' | 'failed';
}

export interface Playlist {
	id: string;
	name: string;
	kind: 'url' | 'file';
	/** http(s) address or file path on the box */
	location: string;
	/** XMLTV address the playlist names (url-tvg) or the user gave */
	epgUrl?: string;
	autoUpdate: 'off' | 'start' | 'daily';
	updated?: number;
	channelCount: number;
	groups: string[];
	status: 'ok' | 'updating' | 'error';
	error?: string;
}

export interface PlaylistInput {
	name: string;
	kind: 'url' | 'file';
	location: string;
	epgUrl?: string;
	autoUpdate: Playlist['autoUpdate'];
}

export type TunerType = 'DVB-S2' | 'DVB-C' | 'DVB-T2';

export interface Satellite {
	/** tenths of degrees, east positive: 192 = 19.2°E */
	position: number;
	name: string;
}

/** how the dish hangs on the tuner — backend/modules/dvb/sec.h */
export type SwitchType =
	| 'none' // one LNB straight on the tuner
	| 'toneburst' // mini DiSEqC A/B
	| 'diseqc-1.0' // committed switch, 4 inputs
	| 'diseqc-1.1' // cascade of uncommitted + committed switches, up to 64 inputs
	| 'diseqc-1.2' // positioner, stored positions
	| 'usals' // positioner, positions calculated from the site
	| 'unicable' // EN 50494: 8 user bands, positions A/B
	| 'jess'; // Unicable II / JESS, EN 50607: 32 user bands, 64 positions

export interface LnbConfig {
	/** input this satellite comes in on: 0-based (A = 0). DiSEqC 1.0 port,
	 *  1.1 input (cascade × port), tone burst A/B, single-cable position */
	input: number;
	/** tenths of degrees, east positive */
	satellite: number;
	lnb: 'universal' | 'single' | 'c-band' | 'custom';
	/** MHz, for 'single' (lofLow) and 'custom' */
	lofLow?: number;
	lofHigh?: number;
	lofSwitch?: number;
	/** DiSEqC 1.2: stored motor position 1–255 */
	rotorIndex?: number;
	/** overrides; normally automatic from polarisation and band */
	power?: 'auto' | '13v' | '18v' | 'off';
	tone?: 'auto' | 'on' | 'off';
}

export interface TunerConfig {
	mode: 'off' | 'sat' | 'loop' | 'cable' | 'terrestrial';
	/** sat: switching between dish and tuner */
	switch?: SwitchType;
	/** DiSEqC 1.0/1.1: repeats (0–3) */
	repeats?: number;
	/** DiSEqC 1.1: which command first */
	order?: 'uncommitted-first' | 'committed-first';
	/** DiSEqC 1.0: an extra tone burst switch behind the committed one */
	toneBurstAfter?: boolean;
	/** DiSEqC 1.1: inputs in use (4–64) */
	inputs?: number;
	/** single cable */
	unicable?: {
		/** 1-based as printed on the multiswitch: UB1 … */
		userBand: number;
		/** centre frequency of the user band, MHz */
		frequency: number;
		/** PIN-protected (MDU) installations, 0–255 */
		pin?: number;
		/** positions in use: EN 50494 1–2, EN 50607 1–64 */
		positions: number;
	};
	/** motor */
	positioner?: { latitude: number; longitude: number; motorAt18V: boolean };
	lnbs: LnbConfig[];
	/** loop: tuner index this one is fed through; FBC link in 'loop'/'twin':
	 *  the root whose input it uses */
	loopFrom?: number;
	/** FBC link tuners (mode 'loop'):
	 *  auto – tied at zap time to any root of the set that already carries
	 *         the same satellite/polarisation/band;
	 *  loop – fixed to the root in loopFrom, the LNB is left to that root;
	 *  twin – on the input of loopFrom with control of its own (single cable
	 *         with its own user band) */
	fbcLink?: 'auto' | 'loop' | 'twin';
	/** terrestrial: 5V antenna power */
	antennaPower?: boolean;
}

export interface Tuner {
	/** 0-based over all adapters in (adapter, frontend) order */
	index: number;
	/** /dev/dvb/adapter<adapter>/frontend<frontend>: built-in tuners are on
	 *  adapter 0, USB sticks and further cards on 1 and up */
	adapter: number;
	frontend: number;
	name: string;
	types: TunerType[];
	/** shared: lent to another box (tuner sharing) */
	state: 'idle' | 'live' | 'recording' | 'pip' | 'epg' | 'scan' | 'shared' | 'off';
	config: TunerConfig;
	signal?: Signal;
	/** FBC (full band capture) tuners: one set shares the inputs of its
	 *  roots; only built-in ones (adapter 0) */
	fbc?: FbcInfo;
	/** another box's tuner (GET /tuners?remote=true; no config then) */
	remote?: { box: string; boxName: string; tuner: number; free: boolean };
}

/** tuner sharing (module tunershare): GET /api/tunershare */
export interface TunerShareStatus {
	id: string;
	name: string;
	model: string;
	version: string;
	/** offer tuners to paired boxes */
	share: boolean;
	/** use the tuners of paired boxes (only when no own tuner fits) */
	use: boolean;
	/** the driver has virtual tuners (needed to use other boxes' tuners) */
	vtuner: boolean;
	tuners: { tuner: number; name: string; state: Tuner['state']; offered: boolean; types?: TunerType[]; satellites: number[] }[];
	boxes: TunerShareBox[];
	/** boxes that use this one; address and system as last heard (address
	 *  from pairing until then), running as in TunerShareBox */
	clients: { id: string; name: string; online: boolean; tuners: number[]; system?: string; address?: string; running?: string }[];
	/** boxes that asked to pair; the PIN is shown on the TV only */
	pairRequests: { id: string; name: string; expires: number }[];
}

export interface TunerShareBox {
	id: string;
	name: string;
	online: boolean;
	/** this box may use its tuners */
	paired: boolean;
	/** it may use this box's tuners */
	client: boolean;
	/** this box uses its tuners */
	use: boolean;
	/** asked to pair: the PIN it shows is wanted */
	pinWanted: boolean;
	model?: string;
	version?: string;
	address?: string;
	/** speaks this box's version of the protocol (else neither used nor paired) */
	compatible?: boolean;
	/** its software: "evo", "neutrino" */
	system?: string;
	/** offline, but its address is online with another id: that one's system */
	running?: string;
	/** the protocol version both speak, 0 none */
	protocol?: number;
	/** its abilities beyond the base protocol */
	features?: string[];
	/** not compatible: which box needs an update */
	update?: 'this' | 'other';
	/** it offers tuners */
	share?: boolean;
	/** seconds since its last heartbeat */
	lastSeen?: number;
	tuners?: { tuner: number; name?: string; types?: TunerType[]; satellites: number[]; free: boolean; inUse: boolean }[];
}

/** the images in the box's boot slots (module multiboot): GET /api/multiboot */
export interface MultibootStatus {
	/** the running slot and the one that starts next, 0 = none of them */
	current: number;
	next: number;
	/** boxmode of the running system and of the next start; hd51, h7, bre2ze4k */
	mode?: string;
	nextMode?: string;
	slots: {
		number: number;
		/** no image in it */
		empty: boolean;
		name: string;
		version: string;
		/** when the image was built, "2026-12-10" */
		date?: string;
		/** boxmodes to choose from, empty: no choice */
		modes: string[];
	}[];
}

/** ready-made channel lists from the net (module listupdate): GET /api/listupdate */
export interface ListUpdateStatus {
	/** GitHub repository the lists come from */
	source: string;
	/** added to evo's lists, or in place of the chosen satellites' channels */
	mode: 'merge' | 'replace';
	/** when the repository was looked at, 0 = not yet */
	checked: number;
	busy: '' | 'check' | 'install';
	/** the lists' date, "2026-12-01" */
	date?: string;
	error?: string;
	/** of the last installation since evod runs */
	result?: { added: number; updated: number; removed: number; listsAdded: number };
	positions: {
		/** "19.2E" */
		id: string;
		/** tenths of a degree; missing: not a satellite */
		position?: number;
		selected: boolean;
		/** when it was installed, and the date of those lists */
		installed?: number;
		date?: string;
		/** other lists there than the installed ones */
		update: boolean;
	}[];
}

/** waipu.tv (module waiputv): GET /api/waiputv; never holds the login */
export interface WaipuStatus {
	hasUser: boolean;
	hasPassword: boolean;
	loggedIn: boolean;
	subscription: string;
	loginError?: string;
	/** a login with a code waits for its confirmation at `url`; `link`: the
	 *  address with the code in it (QR code) */
	pairing?: { code: string; url: string; link?: string; expires: number };
	/** Google's Widevine module (CDM) is on the box: no device file needed */
	cdm: boolean;
	/** the Widevine device file, and those found on the box */
	wvDevice: string;
	wvDeviceOk: boolean;
	wvDevices: string[];
	/** load the guide from waipu.tv */
	epg: boolean;
	favoritesOnly: boolean;
	epgDetails: boolean;
	channels: number;
	favorites: number;
	/** channels with a stream without DRM */
	/** Unix time, 0 never */
	updated: number;
	epgUpdated: number;
	channelsError?: string;
	epgError?: string;
	busy?: 'channels' | 'epg';
	done?: number;
	total?: number;
}

export interface WaipuChange {
	user?: string;
	password?: string;
	wvDevice?: string;
	epg?: boolean;
	favoritesOnly?: boolean;
	epgDetails?: boolean;
}

export interface TunerShareChange {
	share?: boolean;
	use?: boolean;
	offer?: number[];
	name?: string;
}

export interface FbcInfo {
	setId: number;
	/** a root owns an input; a link has none and is looped from a root */
	root: boolean;
	/** counted from 1 within its kind: input number of a root, link number */
	number: number;
}

export interface ScanRequest {
	tuner: number;
	kind: 'sat' | 'cable' | 'terrestrial';
	satellites?: number[];
	/** cable/terrestrial region or 'full' */
	region?: string;
	network?: boolean;
	freeOnly?: boolean;
	clear?: boolean;
}

/** a cable network (cables.xml) or terrestrial region (terrestrial.xml);
 *  id "full": every channel of the band */
export interface ScanRegion {
	id: string;
	name: string;
	transponders: number;
}

export interface ScanStatus {
	running: boolean;
	progress: number;
	transponder?: string;
	tv: number;
	radio: number;
	found: string[];
	error?: string;
}

export interface NetworkConfig {
	interface: string;
	dhcp: boolean;
	address: string;
	netmask: string;
	gateway: string;
	dns: string[];
	hostname: string;
	mac?: string;
	connected?: boolean;
}

export interface SystemSettings {
	language: 'de' | 'en';
	timezone: string;
	/** 'auto' or a driver mode name ("1080p50", "1080p" = 60 Hz, "2160p24" ...) */
	resolution: string;
	aspect: '16:9' | '4:3';
	aspectMode: 'letterbox' | 'panscan' | 'bestfit' | 'fill';
	audioDigital: 'pcm' | 'passthrough';
	audioLanguage: string;
	/** the AC3 or E-AC3 track before the others of the same language */
	preferAc3?: boolean;
	subtitleLanguage: string;
	infobarSeconds: number;
	zapDigitsSeconds: number;
	/** what the box outputs over HDMI (read only) */
	videoMode?: string;
	/** seconds left to confirm a changed resolution, 0: nothing to confirm */
	resolutionPending?: number;
	/** the modes to offer (read only), tv: the TV reports it over HDMI */
	resolutions?: { mode: string; tv: boolean }[];
	/** during playback the output follows the video's frame rate (24/50/60 Hz) */
	autoFrameRate?: boolean;
}

/** the channel upkeep of the epg module's background pass */
export interface ChannelSettings {
	autoUpdate: boolean;
	autoRemove: boolean;
	/** channels no longer found (read only) */
	gone: number;
	/** the last pass since evod started (read only) */
	last?: { at: number; transponders: number; added: number; updated: number; moved: number; removed: number };
}

export interface EpgSettings {
	sources: { dvb: boolean; xmltv: boolean };
	xmltvUrls: string[];
	days: number;
	updateHours: number;
	/** the end of the last full pass over the transponders */
	updated?: number;
	/** the store (read only) */
	channels?: number;
	events?: number;
	/** the background pass (read only) */
	scan?: { visited: number; total: number; transponder?: string };
	/** the XMLTV guides loaded (read only) */
	xmltv?: { url: string; loaded?: number; channels: number; events: number; error?: string }[];
}

export interface SystemInfo {
	model: string;
	version: string;
	uptime: number;
	cpuLoad: number;
	memTotal: number;
	memFree: number;
	storage: { path: string; total: number; free: number }[];
	update?: { available: boolean; version?: string };
	/** the box is in standby */
	standby?: boolean;
	/** the sleep timer: standby at (Unix s) */
	sleepAt?: number;
	/** evod runs under start_evo and neutrino is installed: "switch to neutrino" works */
	canSwitch?: boolean;
}

export interface Weather {
	location: string;
	temperature: number;
	condition: 'clear' | 'cloudy' | 'rain' | 'snow' | 'storm' | 'fog';
}

export type ServerEvent =
	| { type: 'zap'; current: Current }
	| { type: 'epg'; channelIds: string[] }
	| { type: 'volume'; volume: number; muted: boolean }
	| { type: 'recordings' }
	| { type: 'timers' }
	| { type: 'playlist'; playlist: Playlist }
	| { type: 'scan'; status: ScanStatus }
	| { type: 'signal'; signal: Signal }
	/** the live picture's size once the decoder knows it, and when it changes */
	| { type: 'video'; channelId: string; video: NonNullable<Current['video']> }
	/** another colour theme was chosen (module theme) */
	| { type: 'theme'; theme: string; text: number; titles: number }
	/** the HDMI video mode changed; pending: seconds left to confirm it */
	| { type: 'videomode'; mode: string; pending: number }
	/** the weather module has new data */
	| ({ type: 'weather' } & Weather)
	/** a message to the viewer (module webif) */
	| { type: 'message'; text: string; seconds?: number; key?: string }
	| { type: 'sleep'; at: number | null; warn?: boolean }
	| ({ type: 'cec' } & CecSettings)
	| { type: 'standby'; on: boolean }
	/** the CA module's view of the live channel (null: free to air) */
	| { type: 'ca'; channelId: string; ca: CaInfo | null }
	/** the CI slots changed (a CAM, its menu, what it descrambles) */
	| { type: 'ci'; slots: CiSlot[] }
	/** the HbbTV applications of the live channel (module ait) */
	| ({ type: 'ait' } & AitState)
	| ({ type: 'modules' } & Modules)
	/** a file or stream started or ended (reason: ended, stopped, error, dvb) */
	| { type: 'spectrum'; bands: number[] }
	| { type: 'playback'; active: boolean; kind?: string; title?: string; ref?: string; reason?: string; position?: number; duration?: number }
	/** picture in picture started, ended or failed (error: why, failed: the channel's name) */
	| ({ type: 'pip'; error?: string; failed?: string } & PipState)
	/** tuner sharing changed (boxes, pairing, leases): GET /api/tunershare again */
	| { type: 'tunershare' }
	/** waipu.tv changed (login, channels, guide): GET /api/waiputv again */
	| { type: 'waiputv' }
	/** the ready-made channel lists changed (looked at, installed): GET /api/listupdate again */
	| { type: 'listupdate' };

/** what neutrino's lists are, and when evo last took them (GET /channels/import) */
export interface NeutrinoImportInfo {
	from: string;
	available: boolean;
	/** neutrino's services.xml, Unix time */
	modified?: number;
	/** evo's last import, Unix time (0: never); mode first | overwrite | merge */
	imported: number;
	mode: string;
	channels: number;
	lists: number;
}

/** the parts of an import from neutrino, each from its module */
export type NeutrinoImportPart = 'channels' | 'tuners' | 'weather' | 'meta' | 'recordings' | 'logos';

export type PipPosition = 'top-left' | 'top-right' | 'bottom-left' | 'bottom-right';
export type PipSize = 'small' | 'medium' | 'large';

/** picture in picture (module pip): the second video decoder in a window */
export interface PipState {
	active: boolean;
	channel?: { id: string; name: string; number: number; encrypted?: boolean };
	tuner?: number;
	/** why it ended or did not start: tuner-taken (live TV or a recording
	 *  needed the tuner), standby, no-tuner, stream-error, decoder */
	problem?: string;
	position: PipPosition;
	size: PipSize;
	/** the window in the decoder's plane (planeWidth x planeHeight) */
	window: { x: number; y: number; width: number; height: number; planeWidth: number; planeHeight: number };
}

export interface MediaEntry {
	name: string;
	path: string;
	kind: 'dir' | 'video' | 'audio' | 'image' | 'other';
	size?: number;
	mtime?: number;
}

/* ------------------------------------------------ metadata (TMDB / TVDB) */

export type MetaProvider = 'tmdb' | 'tvdb';

export interface MetaPerson {
	name: string;
	/** character for actors, job for crew */
	role?: string;
	/** evod-cached image URL */
	photo?: string;
}

/** What evod found for a programme, recording or file. Image URLs point at
 *  evod's cache (`/api/meta/image/...`), never straight at the provider. */
export interface MetaInfo {
	provider: MetaProvider;
	/** provider id, e.g. `movie/603` (TMDB) or `series/81189` (TVDB) */
	id: string;
	kind: 'movie' | 'series';
	title: string;
	originalTitle?: string;
	year?: number;
	overview?: string;
	genres: string[];
	/** 0–10 */
	rating?: number;
	votes?: number;
	/** minutes */
	runtime?: number;
	poster?: string;
	backdrop?: string;
	/** series only: the episode the programme was matched to */
	episode?: { season: number; number: number; title?: string; overview?: string; still?: string; aired?: string };
	network?: string;
	directors?: string[];
	cast: MetaPerson[];
	imdbId?: string;
	/** how sure the match is: 'pinned' = chosen by the user */
	match: 'exact' | 'fuzzy' | 'pinned';
}

/** What to look up. evod derives year/season/episode from EIT
 *  (content descriptors, extended event text) where the UI has none. */
export interface MetaQuery {
	title: string;
	subtitle?: string;
	year?: number;
	kind?: 'movie' | 'series';
	eventId?: string;
	channelId?: string;
	recordingId?: string;
	path?: string;
}

/** where the bulky files of the modules are (module storage) */
export interface StorageSettings {
	/** '' the box's flash (each module's own directory), else e.g. /media/sda1/evo */
	dir: string;
	/** false: its medium was missing at start, the flash meanwhile */
	available: boolean;
	/** the media there now */
	options: { path: string; name: string }[];
	parts: { name: string; title: string; path: string; size: number }[];
}

export interface MetaProviderSettings {
	enabled: boolean;
	/** true once a key is stored; the key itself never leaves evod */
	hasKey: boolean;
	/** last check against the provider */
	status?: 'ok' | 'invalid-key' | 'unreachable';
}

export interface MetaSettings {
	tmdb: MetaProviderSettings;
	tvdb: MetaProviderSettings & { hasPin: boolean };
	/** ISO 639-1, falls back to English where a text is missing */
	language: string;
	/** which provider answers first for series (TMDB is always first for movies) */
	seriesProvider: MetaProvider;
	/** look up every new recording in the background */
	autoRecordings: boolean;
	/** show artwork in the programme details */
	showInEpg: boolean;
	cacheDays: number;
	/** bytes held in the cache */
	cacheSize?: number;
}

/** write side of MetaSettings: keys go in, never come back out */
export type MetaSettingsInput = Partial<Omit<MetaSettings, 'tmdb' | 'tvdb' | 'cacheSize'>> & {
	tmdb?: { enabled?: boolean; apiKey?: string };
	tvdb?: { enabled?: boolean; apiKey?: string; pin?: string };
};

/* ---------------------------------------------------------------- modules */

/** evod's feature modules (docs/MODULES.md) */
export interface ModuleStatus {
	name: string;
	title: string;
	version: string;
	state: 'running' | 'disabled' | 'missing-dependency' | 'failed' | 'incompatible' | 'duplicate' | 'stopped';
	/** why it does not run */
	reason?: string;
	/** "built-in" or the .so path */
	source: string;
	/** switched on/off, takes effect when evod restarts */
	restartRequired: boolean;
	depends: string[];
	uses: string[];
	features: string[];
}

export interface Modules {
	modules: ModuleStatus[];
	/** features of the running modules: what the interface may offer */
	features: string[];
}

/* texts for the HELP key (module help): per topic, what can be done there
   and with which keys; key names as nav/keys.ts actions plus "digits",
   "arrows", "updown", "leftright" */
export interface HelpTopic {
	title: string;
	text?: string;
	keys?: { keys: string[]; text: string }[];
}

export interface HelpTexts {
	lang: string;
	topics: Record<string, HelpTopic>;
}
