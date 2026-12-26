/* Backend against evod's HTTP API (docs/API.md). */
import { ApiError, type Backend } from './backend';
import type { Channel, Current, MetaInfo, ServerEvent } from './types';
import { t } from '../lib/i18n';

async function call<T>(method: string, path: string, body?: unknown): Promise<T> {
	let res: Response;
	try {
		res = await fetch(path, {
			method,
			headers: body !== undefined ? { 'Content-Type': 'application/json' } : undefined,
			body: body !== undefined ? JSON.stringify(body) : undefined,
		});
	} catch (e) {
		throw new ApiError(0, 'unreachable', t('Die Box antwortet nicht'));
	}
	if (res.status === 204) return undefined as T;
	const text = await res.text();
	let data: any = undefined;
	if (text) {
		try {
			data = JSON.parse(text);
		} catch {
			throw new ApiError(res.status, 'bad-answer', text.slice(0, 200));
		}
	}
	if (!res.ok) throw new ApiError(res.status, data?.error ?? 'error', data?.message ?? res.statusText);
	return data as T;
}

const get = <T>(p: string) => call<T>('GET', p);
const post = <T>(p: string, b: unknown = {}) => call<T>('POST', p, b);
const put = <T>(p: string, b: unknown) => call<T>('PUT', p, b);
const del = <T>(p: string) => call<T>('DELETE', p);
const q = (o: Record<string, string | number | boolean | undefined>) =>
	Object.entries(o)
		.filter(([, v]) => v !== undefined)
		.map(([k, v]) => `${k}=${encodeURIComponent(String(v))}`)
		.join('&');

/** base: evod elsewhere (?box=); token: its API token (api.secret.json on
 *  the box), which evod wants from anyone but the box itself — sent as
 *  ?token= on every address, so event streams and images carry it too */
export function createClient(base = '', token = ''): Backend {
	const b = (p: string) => base + p + (token ? (p.includes('?') ? '&' : '?') + 'token=' + encodeURIComponent(token) : '');
	/* evod answers with cache paths (/api/meta/image/...); a UI served from
	 * elsewhere (?box=) needs them absolute */
	const abs = (u?: string) => (u && u.startsWith('/') ? b(u) : u);
	const img = (m: MetaInfo): MetaInfo => ({
		...m,
		poster: abs(m.poster),
		backdrop: abs(m.backdrop),
		cast: m.cast.map((p) => ({ ...p, photo: abs(p.photo) })),
		episode: m.episode && { ...m.episode, still: abs(m.episode.still) },
	});
	return {
		kind: 'evod',
		sources: () => get(b('/api/sources')),
		bouquets: (mode) => get(b(`/api/bouquets?${q({ mode: typeof mode === 'boolean' ? (mode ? 'radio' : 'tv') : mode })}`)),
		channels: (id) => get(b(`/api/bouquets/${encodeURIComponent(id)}/channels`)),
		channel: (id) => get(b(`/api/channels/${id}`)),
		logoUrl: (ch: Channel) => (ch.logo ? b(`/api/channels/${ch.id}/logo`) : undefined),
		setFavorites: (ids) => put(b('/api/favorites'), { channels: ids }),
		moveChannel: (bq, ch, to) => post(b(`/api/bouquets/${encodeURIComponent(bq)}/move`), { channel: ch, index: to }),
		removeChannel: (bq, ch) => del(b(`/api/bouquets/${encodeURIComponent(bq)}/channels/${ch}`)),
		renameBouquet: (bq, name) => put(b(`/api/bouquets/${encodeURIComponent(bq)}/name`), { name }),
		setBouquetOrder: (ids) => put(b('/api/bouquets/order'), { ids }),

		current: () => get<Current>(b('/api/current')),
		zap: (id, bouquet) => post<Current>(b('/api/zap'), bouquet ? { channel: id, bouquet } : { channel: id }),
		zapRelative: (step) => post<Current>(b('/api/zap'), { step }),
		playRecording: (id) => post(b(`/api/recordings/${id}/play`)),
		stopPlayback: () => post(b('/api/playback/stop')),
		playHdmiIn: () => post(b('/api/playback/hdmi')),
		playUrl: (url, title, kind = 'media', start) => post(b('/api/playback/play'), { url, title, kind, start }),
		playback: () => get(b('/api/playback')),
		playbackControl: (action) => post(b(`/api/playback/${action}`)),
		seek: (seconds, absolute) => post(b('/api/playback/seek'), { seconds, relative: !absolute }),
		// page pixels; evod maps them onto the video plane
		videoWindow: (r) => post(b('/api/video/window'), r ? { ...r, page_width: innerWidth, page_height: innerHeight } : { full: true }),
		volume: () => get(b('/api/volume')),
		setVolume: (v) => put(b('/api/volume'), v),
		selectAudio: (id) => put(b('/api/current/audio'), { track: id }),

		nowNext: (ids) => get(b(`/api/epg/now?${q({ channels: ids.join(',') })}`)),
		events: (id, from, to) => get(b(`/api/epg/channel/${id}?${q({ from, to })}`)),
		grid: (ids, from, to) => get(b(`/api/epg/grid?${q({ channels: ids.join(','), from, to })}`)),
		searchEpg: (query) => get(b(`/api/epg/search?${q({ q: query })}`)),

		recordings: () => get(b('/api/recordings')),
		deleteRecording: (id) => del(b(`/api/recordings/${id}`)),
		media: (path) => get(b(`/api/media?${q({ path })}`)),
		playFile: (path) => post(b('/api/media/play'), { path }),
		timers: () => get(b('/api/timers')),
		addTimer: (t) => post(b('/api/timers'), t),
		deleteTimer: (id) => del(b(`/api/timers/${id}`)),
		recordNow: () => post(b('/api/recordings/now')),
		startTimeshift: () => post(b('/api/timeshift'), {}),
		stopTimeshift: () => del(b('/api/timeshift')),
		neutrinoImportInfo: () => get(b('/api/channels/import')),
		importFromNeutrino: (part, mode) => post(b(`/api/${part}/import`), { mode }),
		ait: () => get(b('/api/ait')),
		hbbtvStop: () => post(b('/api/hbbtv/stop')),
		help: (lang) => get(b(`/api/help?lang=${encodeURIComponent(lang)}`)),
		themeSettings: () => get(b('/api/settings/theme')),
		stbProc: () => get(b('/api/settings/stbproc')),
		setStbProc: (change) => put(b('/api/settings/stbproc'), change),
		cecSettings: () => get(b('/api/settings/cec')),
		setCec: (change) => put(b('/api/settings/cec'), change),
		cecVolume: (action) => post(b(`/api/cec/volume/${action}`)),
		setTheme: (change) => put(b('/api/settings/theme'), change),
		frontpanel: () => get(b('/api/settings/frontpanel')),
		frontpanelShow: (what) => post(b('/api/frontpanel/show'), { what }),
		multiboot: () => get(b('/api/multiboot')),
		selectSlot: (slot, mode) => post(b('/api/multiboot/select'), { slot, mode }),
		listUpdate: () => get(b('/api/listupdate')),
		setListUpdate: (c) => put(b('/api/listupdate'), c),
		checkListUpdate: () => post(b('/api/listupdate/check')),
		installListUpdate: () => post(b('/api/listupdate/install')),
		waipu: () => get(b('/api/waiputv')),
		setWaipu: (c) => put(b('/api/waiputv'), c),
		waipuLogin: () => post(b('/api/waiputv/login')),
		waipuCancelLogin: () => del(b('/api/waiputv/login?pairing=true')),
		waipuSignOut: () => del(b('/api/waiputv/login')),
		waipuRefresh: (what) => post(b('/api/waiputv/refresh'), { what }),
		tunerShare: () => get(b('/api/tunershare')),
		setTunerShare: (c) => put(b('/api/tunershare'), c),
		pairBox: (id) => post(b(`/api/tunershare/boxes/${encodeURIComponent(id)}/pair`)),
		pairPin: (id, pin) => post(b(`/api/tunershare/boxes/${encodeURIComponent(id)}/pin`), { pin }),
		useBox: (id, use) => put(b(`/api/tunershare/boxes/${encodeURIComponent(id)}`), { use }),
		forgetBox: (id) => del(b(`/api/tunershare/boxes/${encodeURIComponent(id)}`)),
		revokeClient: (id) => del(b(`/api/tunershare/clients/${encodeURIComponent(id)}`)),
		pip: () => get(b('/api/pip')),
		startPip: (channel) => post(b('/api/pip'), channel ? { channel } : {}),
		stopPip: () => del(b('/api/pip')),
		swapPip: () => post(b('/api/pip/swap')),
		setPip: (s) => put(b('/api/pip'), s),

		playlists: () => get(b('/api/iptv/playlists')),
		addPlaylist: (p) => post(b('/api/iptv/playlists'), p),
		updatePlaylist: (id, p) => put(b(`/api/iptv/playlists/${id}`), p),
		deletePlaylist: (id) => del(b(`/api/iptv/playlists/${id}`)),
		refreshPlaylist: (id) => post(b(`/api/iptv/playlists/${id}/refresh`)),
		playlistChannels: (id) => get(b(`/api/iptv/playlists/${id}/channels`)),

		tuners: () => get(b('/api/tuners')),
		setTunerConfig: (i, c) => put(b(`/api/tuners/${i}`), c),
		satellites: () => get(b('/api/satellites')),
		scanRegions: (kind) => get(b(`/api/scan/regions?${q({ kind })}`)),
		startScan: (r) => post(b('/api/scan'), r),
		scanStatus: () => get(b('/api/scan')),
		stopScan: () => del(b('/api/scan')),

		modules: () => get(b('/api/modules')),
		setModuleEnabled: (name, enabled) => put(b(`/api/modules/${encodeURIComponent(name)}`), { enabled }),

		caStatus: () => get(b('/api/ca/status')),
		softcams: () => get(b('/api/ca/softcams')),
		softcam: (id, action) => post(b(`/api/ca/softcams/${encodeURIComponent(id)}/${action}`)),
		ciSlots: () => get(b('/api/ca/ci')),
		ciAction: (slot, action) => post(b(`/api/ca/ci/${slot}/${action}`), {}),
		ciAnswer: (slot, choice) => post(b(`/api/ca/ci/${slot}/answer`), { choice }),
		ciEnquiry: (slot, text) => post(b(`/api/ca/ci/${slot}/enquiry`), text === null ? { cancel: true } : { text }),
		ciSettings: () => get(b('/api/settings/ci')),
		setCiSettings: (s) => put(b('/api/settings/ci'), s),

		meta: (m) => get<MetaInfo | null>(b(`/api/meta?${q({ ...m })}`)).then((r) => r && img(r)),
		metaSearch: (m) => get<MetaInfo[]>(b(`/api/meta/search?${q({ ...m })}`)).then((l) => l.map(img)),
		pinMeta: (target, match) => put<MetaInfo | null>(b('/api/meta/pin'), { ...target, match }).then((r) => r && img(r)),
		storage: () => get(b('/api/settings/storage')),
		setStorage: (dir) => put(b('/api/settings/storage'), { dir }),
		metaSettings: () => get(b('/api/settings/meta')),
		setMetaSettings: (s) => put(b('/api/settings/meta'), s),
		testMeta: (p) => post(b(`/api/meta/test/${p}`)),
		clearMetaCache: () => del(b('/api/meta/cache')),

		systemSettings: () => get(b('/api/settings/system')),
		setSystemSettings: (s) => put(b('/api/settings/system'), s),
		resolution: (action) => post(b(`/api/settings/system/resolution/${action}`), {}),
		channelSettings: () => get(b('/api/settings/channels')),
		setChannelSettings: (s) => put(b('/api/settings/channels'), s),
		epgSettings: () => get(b('/api/settings/epg')),
		setEpgSettings: (s) => put(b('/api/settings/epg'), s),
		refreshEpg: () => post(b('/api/epg/refresh')),
		network: () => get(b('/api/network')),
		setNetwork: (n) => put(b('/api/network'), n),
		phoneRemote: (renew) => (renew ? post(b('/api/phone-remote/renew')) : get(b('/api/phone-remote'))),
		systemInfo: () => get(b('/api/system')),
		weather: () => get(b('/api/weather')),
		system: (action) => post(b(`/api/system/${action}`)),
		sleepTimer: () => get(b('/api/system/sleep')),
		setSleep: (s) => post(b('/api/system/sleep'), s),

		subscribe(fn) {
			const es = new EventSource(b('/api/events'));
			// every type of ServerEvent: EventSource only hands over named events listened to
			const names: ServerEvent['type'][] = ['zap', 'epg', 'volume', 'recordings', 'timers', 'playlist', 'scan', 'signal', 'video', 'videomode', 'weather', 'theme', 'standby', 'ca', 'ait', 'modules', 'playback', 'pip', 'message', 'cec', 'sleep', 'ci', 'spectrum', 'tunershare', 'waiputv', 'listupdate'];
			const handlers = names.map((type) => {
				const h = (m: MessageEvent) => {
					try {
						fn({ type, ...JSON.parse(m.data) } as ServerEvent);
					} catch {
						/* a broken event is dropped, the next one counts */
					}
				};
				es.addEventListener(type, h as EventListener);
				return [type, h] as const;
			});
			return () => {
				for (const [t, h] of handlers) es.removeEventListener(t, h as EventListener);
				es.close();
			};
		},
	};
}
