/* What the interface needs from the box. client.ts implements it against
 * evod (docs/API.md), mock.ts with clearly marked mock data. */
import type { ListUpdateStatus, MultibootStatus, AitState, Bouquet, ListMode, CaInfo, Channel, ChannelSettings, CiSettings, CiSlot, Current, TimeshiftState, EpgEvent, EpgSettings, MediaEntry, MetaInfo, MetaProvider, MetaProviderSettings, MetaQuery, MetaSettings, MetaSettingsInput, Modules, NetworkConfig, NeutrinoImportInfo, NeutrinoImportPart, NowNext, PipPosition, PipSize, PipState, PlaybackInfo, Playlist, PlaylistInput, Recording, Satellite, ScanRegion, ScanRequest, ScanStatus, ServerEvent, Softcam, Source, SystemInfo, SystemSettings, HelpTexts, ThemeChange, ThemeSettings, Timer, Tuner, TunerConfig, TunerShareChange, TunerShareStatus, WaipuChange, WaipuStatus, Weather, CecSettings, StbProcSettings, StorageSettings } from './types';

export interface Backend {
	readonly kind: 'evod' | 'mock';

	// channels
	sources(): Promise<{ source: Source; channels: number; available: boolean }[]>;
	/** the lists of a mode (true/false: radio/TV, as before) */
	bouquets(mode: ListMode | boolean): Promise<Bouquet[]>;
	channels(bouquetId: string): Promise<Channel[]>;
	channel(id: string): Promise<Channel>;
	logoUrl(ch: Channel): string | undefined;
	setFavorites(channelIds: string[]): Promise<void>;
	moveChannel(bouquetId: string, channelId: string, toIndex: number): Promise<void>;
	removeChannel(bouquetId: string, channelId: string): Promise<void>;
	renameBouquet(bouquetId: string, name: string): Promise<void>;
	/** the user's own lists (kind user) in this order; the others stay */
	setBouquetOrder(bouquetIds: string[]): Promise<void>;

	// playback
	current(): Promise<Current>;
	/** bouquet: the list it was picked from (CH +/- step in it, the web
	 *  interface opens it) */
	zap(channelId: string, bouquet?: string): Promise<Current>;
	zapRelative(step: number): Promise<Current>;
	playRecording(id: string): Promise<void>;
	stopPlayback(): Promise<void>;
	/** the HDMI input as the picture (feature hdmi-in); stopPlayback ends it */
	playHdmiIn(): Promise<void>;
	/** any file or address */
	playUrl(url: string, title?: string, kind?: 'media' | 'iptv' | 'recording', start?: number): Promise<Current>;
	playback(): Promise<PlaybackInfo>;
	playbackControl(action: 'pause' | 'resume' | 'toggle'): Promise<PlaybackInfo>;
	/** seconds, relative to the position unless absolute */
	seek(seconds: number, absolute?: boolean): Promise<PlaybackInfo>;
	/** null: full screen */
	videoWindow(rect: { x: number; y: number; width: number; height: number } | null): Promise<void>;
	volume(): Promise<{ volume: number; muted: boolean }>;
	setVolume(v: { volume?: number; muted?: boolean }): Promise<{ volume: number; muted: boolean }>;
	selectAudio(trackId: number): Promise<void>;

	// EPG
	nowNext(channelIds: string[]): Promise<NowNext[]>;
	events(channelId: string, from: number, to: number): Promise<EpgEvent[]>;
	grid(channelIds: string[], from: number, to: number): Promise<Record<string, EpgEvent[]>>;
	searchEpg(query: string): Promise<EpgEvent[]>;

	// recordings and timers
	recordings(): Promise<Recording[]>;
	deleteRecording(id: string): Promise<void>;
	/** media directories (`/media/...`); '' lists the mounted media */
	media(path: string): Promise<{ path: string; parent?: string; entries: MediaEntry[] }>;
	playFile(path: string): Promise<void>;
	timers(): Promise<Timer[]>;
	addTimer(t: { type: Timer['type']; channelId: string; eventId?: string; start: number; end: number; title: string; repeat: Timer['repeat'] }): Promise<Timer>;
	deleteTimer(id: string): Promise<void>;
	recordNow(): Promise<void>;
	/** pause live TV (timeshift); end it: back to live */
	startTimeshift(): Promise<TimeshiftState>;
	stopTimeshift(): Promise<void>;

	// neutrino's lists and settings into evo's own files
	neutrinoImportInfo(): Promise<NeutrinoImportInfo>;
	importFromNeutrino(part: NeutrinoImportPart, mode: 'overwrite' | 'merge'): Promise<Record<string, unknown>>;

	// texts for the HELP key (module help), in the interface's language
	help(lang: string): Promise<HelpTexts>;

	// colour themes (module theme)
	themeSettings(): Promise<ThemeSettings>;
	// picture and sound settings in /proc/stb (module stbproc); null: back to the default
	stbProc(): Promise<StbProcSettings>;
	setStbProc(change: Record<string, string | number | null> | { reset: true }): Promise<StbProcSettings>;
	// HDMI-CEC (module cec)
	cecSettings(): Promise<CecSettings>;
	setCec(change: Partial<CecSettings>): Promise<CecSettings>;
	/** the volume keys to the television or AV receiver */
	cecVolume(action: 'up' | 'down' | 'mute'): Promise<void>;
	setTheme(change: ThemeChange): Promise<ThemeSettings>;

	// HbbTV applications of the live channel (module ait)
	ait(): Promise<AitState>;
	/** ends what an HbbTV application played, the live picture whole again (module player) */
	hbbtvStop(): Promise<void>;

	/** the front display (module frontpanel): text or a picture */
	frontpanel(): Promise<{ kind: 'text' | 'color' }>;
	/** what a text display shows: the clock without a key for a while, else the channel */
	frontpanelShow(what: 'clock' | 'channel'): Promise<void>;
	// boot slots (module multiboot)
	multiboot(): Promise<MultibootStatus>;
	/** what starts next; the restart itself is system('reboot') */
	selectSlot(slot: number, mode?: string): Promise<MultibootStatus>;
	// ready-made channel lists (module listupdate)
	listUpdate(): Promise<ListUpdateStatus>;
	setListUpdate(change: { positions?: string[]; mode?: ListUpdateStatus['mode'] }): Promise<ListUpdateStatus>;
	/** looks at the repository again */
	checkListUpdate(): Promise<ListUpdateStatus>;
	/** loads the chosen positions; runs on, see status.busy and .result */
	installListUpdate(): Promise<ListUpdateStatus>;
	// waipu.tv (module waiputv)
	waipu(): Promise<WaipuStatus>;
	setWaipu(change: WaipuChange): Promise<WaipuStatus>;
	/** asks for a code to confirm at waipu.tv (status.pairing) */
	waipuLogin(): Promise<WaipuStatus>;
	/** stops waiting for the code */
	waipuCancelLogin(): Promise<WaipuStatus>;
	waipuSignOut(): Promise<WaipuStatus>;
	waipuRefresh(what: 'channels' | 'epg'): Promise<WaipuStatus>;

	// tuner sharing (module tunershare)
	tunerShare(): Promise<TunerShareStatus>;
	setTunerShare(change: TunerShareChange): Promise<TunerShareStatus>;
	/** the other box shows a PIN on its TV */
	pairBox(id: string): Promise<TunerShareStatus>;
	pairPin(id: string, pin: string): Promise<TunerShareStatus>;
	useBox(id: string, use: boolean): Promise<TunerShareStatus>;
	forgetBox(id: string): Promise<void>;
	revokeClient(id: string): Promise<void>;
	// picture in picture (module pip)
	pip(): Promise<PipState>;
	/** a channel in the window (without one: the live channel) */
	startPip(channelId?: string): Promise<PipState>;
	stopPip(): Promise<PipState>;
	/** live TV and the window change channels */
	swapPip(): Promise<PipState>;
	setPip(s: { position?: PipPosition; size?: PipSize }): Promise<PipState>;

	// IPTV
	playlists(): Promise<Playlist[]>;
	addPlaylist(p: PlaylistInput): Promise<Playlist>;
	updatePlaylist(id: string, p: PlaylistInput): Promise<Playlist>;
	deletePlaylist(id: string): Promise<void>;
	refreshPlaylist(id: string): Promise<Playlist>;
	playlistChannels(id: string): Promise<Channel[]>;

	// tuners and scan
	tuners(): Promise<Tuner[]>;
	setTunerConfig(index: number, c: TunerConfig): Promise<Tuner>;
	satellites(): Promise<Satellite[]>;
	/** the cable networks / terrestrial regions to scan, "full" first */
	scanRegions(kind: 'cable' | 'terrestrial'): Promise<ScanRegion[]>;
	startScan(r: ScanRequest): Promise<ScanStatus>;
	scanStatus(): Promise<ScanStatus>;
	stopScan(): Promise<void>;

	// modules (docs/MODULES.md)
	modules(): Promise<Modules>;
	/** takes effect when evod restarts (restartRequired) */
	setModuleEnabled(name: string, enabled: boolean): Promise<Modules>;

	// conditional access
	/** what descrambles the live channel (ca-softcam) */
	caStatus(): Promise<{ channelId: string; ca: CaInfo | null }>;
	softcams(): Promise<Softcam[]>;
	softcam(id: string, action: 'start' | 'stop' | 'restart' | 'activate'): Promise<Softcam[]>;
	ciSlots(): Promise<CiSlot[]>;
	/** the CAM's main menu, close its menu, reset the slot */
	ciAction(slot: number, action: 'menu' | 'close' | 'reset'): Promise<CiSlot[]>;
	/** a menu entry (1…n) or back (0) */
	ciAnswer(slot: number, choice: number): Promise<CiSlot[]>;
	/** the answer to the CAM's question; null: cancelled */
	ciEnquiry(slot: number, text: string | null): Promise<CiSlot[]>;
	ciSettings(): Promise<CiSettings>;
	setCiSettings(s: Partial<CiSettings>): Promise<CiSettings>;

	// metadata (TMDB / TVDB, docs/ARCHITECTURE.md "Metadata")
	/** best match, or null (nothing found, or no provider set up) */
	meta(q: MetaQuery): Promise<MetaInfo | null>;
	/** candidates for picking a match by hand */
	metaSearch(q: MetaQuery): Promise<MetaInfo[]>;
	/** pin a match for a recording or file (null = back to automatic) */
	pinMeta(target: { recordingId?: string; path?: string }, match: { provider: MetaProvider; id: string } | null): Promise<MetaInfo | null>;
	storage(): Promise<StorageSettings>;
	/** takes the files along, so it may last */
	setStorage(dir: string): Promise<StorageSettings>;
	metaSettings(): Promise<MetaSettings>;
	setMetaSettings(s: MetaSettingsInput): Promise<MetaSettings>;
	/** checks the stored key against the provider */
	testMeta(provider: MetaProvider): Promise<MetaProviderSettings>;
	clearMetaCache(): Promise<void>;

	// settings and system
	systemSettings(): Promise<SystemSettings>;
	setSystemSettings(s: Partial<SystemSettings>): Promise<SystemSettings>;
	/** keep the changed resolution, or go back to the one before */
	resolution(action: 'confirm' | 'revert'): Promise<SystemSettings>;
	channelSettings(): Promise<ChannelSettings>;
	setChannelSettings(s: Partial<Pick<ChannelSettings, 'autoUpdate' | 'autoRemove'>>): Promise<ChannelSettings>;
	epgSettings(): Promise<EpgSettings>;
	setEpgSettings(s: Partial<EpgSettings>): Promise<EpgSettings>;
	refreshEpg(): Promise<void>;
	network(): Promise<NetworkConfig>;
	setNetwork(n: NetworkConfig): Promise<NetworkConfig>;
	/** the phone key of the TV's QR code (the remote in the web interface
	 *  without the login); renew: a new one, phones with the old one are out */
	phoneRemote(renew?: boolean): Promise<{ key: string }>;
	systemInfo(): Promise<SystemInfo>;
	weather(): Promise<Weather | null>;
	/** the sleep timer (system module): standby at, null = none */
	sleepTimer(): Promise<{ at: number | null }>;
	setSleep(s: { at?: number; minutes?: number; off?: boolean }): Promise<{ at: number | null }>;
	system(action: 'reboot' | 'restart-ui' | 'standby' | 'wakeup' | 'shutdown' | 'neutrino' | 'update'): Promise<void>;

	/** server events; returns the unsubscribe function */
	subscribe(fn: (e: ServerEvent) => void): () => void;
}

export class ApiError extends Error {
	constructor(
		public status: number,
		public code: string,
		message: string,
	) {
		super(message);
	}
}
