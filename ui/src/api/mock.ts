/* ========================================================================
 *  MOCK DATA — not from a box.
 *
 *  A Backend that answers from memory so the interface can be developed and
 *  tested without evod (desktop browser, ?mock=1). Channel names are real
 *  German channels for a realistic look; programmes, signal values,
 *  recordings and playlists are invented. No logos are shipped: the
 *  interface draws a monogram for every channel without one.
 * ======================================================================== */
import { ApiError, type Backend } from './backend';
import helpTexts from '../../../backend/modules/help/help.json';
import type {
	AitState,
	CiSettings,
	CiSlot,
	ThemeInfo,
	ThemeSettings,
	Bouquet,
	Channel,
	Current,
	MediaEntry,
	Modules,
	ModuleStatus,
	MetaInfo,
	MetaProvider,
	MetaSettings,
	StorageSettings,
	EpgEvent,
	ChannelSettings,
	EpgSettings,
	NetworkConfig,
	PipState,
	TunerShareStatus,
	WaipuStatus,
	ListUpdateStatus,
	MultibootStatus,
	Playlist,
	Recording,
	ScanStatus,
	ServerEvent,
	Softcam,
	SystemSettings,
	Timer,
	Tuner,
	HelpTexts,
	CecSettings, StbProcItem,
} from './types';

const MIN = 60;
const HOUR = 3600;
const now = () => Math.floor(Date.now() / 1000);
const delay = <T>(v: T, ms = 120 + Math.random() * 180): Promise<T> =>
	new Promise((r) => setTimeout(() => r(structuredCloneSafe(v)), ms));

function structuredCloneSafe<T>(v: T): T {
	return v === undefined ? v : JSON.parse(JSON.stringify(v));
}

/* ---------------------------------------------------------------- channels */

type Genre = 'public' | 'private' | 'news' | 'sport' | 'kids' | 'docu' | 'music' | 'regional' | 'culture';

const SAT: [string, Genre, boolean?, boolean?][] = [
	['Das Erste HD', 'public', true],
	['ZDF HD', 'public', true],
	['RTL HD', 'private', true, true],
	['SAT.1 HD', 'private', true, true],
	['ProSieben HD', 'private', true, true],
	['VOX HD', 'private', true, true],
	['kabel eins HD', 'private', true, true],
	['RTLZWEI HD', 'private', true, true],
	['3sat HD', 'culture', true],
	['arte HD', 'culture', true],
	['phoenix HD', 'news', true],
	['tagesschau24 HD', 'news', true],
	['ZDFneo HD', 'public', true],
	['ZDFinfo HD', 'docu', true],
	['ONE HD', 'public', true],
	['KiKA HD', 'kids', true],
	['BR Fernsehen Süd HD', 'regional', true],
	['WDR HD Köln', 'regional', true],
	['NDR FS HH HD', 'regional', true],
	['SWR BW HD', 'regional', true],
	['hr-fernsehen HD', 'regional', true],
	['MDR Sachsen HD', 'regional', true],
	['rbb Berlin HD', 'regional', true],
	['n-tv', 'news'],
	['WELT', 'news'],
	['DMAX', 'docu'],
	['Tele 5', 'private'],
	['SPORT1', 'sport'],
	['Eurosport 1', 'sport'],
	['Comedy Central', 'private'],
	['sixx', 'private'],
	['ProSieben MAXX', 'private'],
	['SAT.1 Gold', 'private'],
	['NITRO', 'private'],
	['Super RTL', 'kids'],
	['Disney Channel', 'kids'],
	['DELUXE MUSIC', 'music'],
	['ServusTV HD Deutschland', 'private', true],
	['ANIXE HD Serie', 'private', true],
	['QVC', 'private'],
];

const CABLE: [string, Genre, boolean?][] = [
	['Das Erste HD', 'public', true],
	['ZDF HD', 'public', true],
	['WDR HD Köln', 'regional', true],
	['3sat HD', 'culture', true],
	['n-tv', 'news'],
	['DMAX', 'docu'],
];

const DVBT: [string, Genre, boolean?][] = [
	['Das Erste HD', 'public', true],
	['ZDF HD', 'public', true],
	['arte HD', 'culture', true],
	['phoenix HD', 'news', true],
	['KiKA HD', 'kids', true],
];

const RADIO: [string, Genre][] = [
	['Bayern 3', 'music'],
	['SWR3', 'music'],
	['1LIVE', 'music'],
	['NDR 2', 'music'],
	['Deutschlandfunk', 'news'],
	['Deutschlandfunk Kultur', 'culture'],
	['hr3', 'music'],
	['radioeins', 'music'],
	['MDR JUMP', 'music'],
	['BR-KLASSIK', 'culture'],
];

const IPTV: [string, string, Genre][] = [
	['DW English', 'News', 'news'],
	['Euronews Deutsch', 'News', 'news'],
	['France 24 English', 'News', 'news'],
	['Red Bull TV', 'Sport', 'sport'],
	['Bloomberg TV', 'News', 'news'],
	['NASA TV', 'Doku', 'docu'],
	['Radio Bremen TV', 'Regional', 'regional'],
	['Hamburg 1', 'Regional', 'regional'],
	['München TV', 'Regional', 'regional'],
	['Deluxe Lounge HD', 'Musik', 'music'],
];

const genreOf = new Map<string, Genre>();
const channels: Channel[] = [];

function addChannels(list: [string, Genre, boolean?, boolean?][], source: Channel['source'], radio = false, start = 1) {
	list.forEach(([name, genre, hd, enc], i) => {
		const id = `${source}-${radio ? 'r' : 't'}-${i + 1}`;
		genreOf.set(id, genre);
		channels.push({
			id,
			number: start + i,
			name,
			source,
			radio,
			hd: !!hd,
			encrypted: !!enc,
			provider: genre === 'public' || genre === 'regional' || genre === 'culture' ? 'ARD/ZDF' : 'Privat',
			position: source === 'sat' ? '19.2°E' : undefined,
		});
	});
}
addChannels(SAT, 'sat');
addChannels(CABLE, 'cable', false, 101);
addChannels(DVBT, 'terrestrial', false, 201);
addChannels(RADIO, 'sat', true, 1);
IPTV.forEach(([name, group, genre], i) => {
	const id = `iptv-1-${i + 1}`;
	genreOf.set(id, genre);
	channels.push({
		id,
		number: 301 + i,
		name,
		source: 'iptv',
		radio: false,
		hd: true,
		playlistId: 'pl-1',
		group,
		tvgId: name.replace(/\s+/g, '').toLowerCase() + '.de',
		url: `https://example.invalid/live/${i + 1}.m3u8`,
	});
});

let favorites: string[] = ['sat-t-1', 'sat-t-2', 'sat-t-5', 'sat-t-11', 'sat-t-24', 'iptv-1-1'];

const userBouquets: { id: string; name: string; ids: string[] }[] = [
	{ id: 'u-news', name: 'Nachrichten', ids: channels.filter((c) => genreOf.get(c.id) === 'news' && !c.radio).map((c) => c.id) },
	{ id: 'u-kids', name: 'Kinder', ids: channels.filter((c) => genreOf.get(c.id) === 'kids').map((c) => c.id) },
];

function bouquetChannels(id: string): Channel[] {
	const byId = (ids: string[]) => ids.map((i) => channels.find((c) => c.id === i)!).filter(Boolean);
	switch (id) {
		case 'fav':
			return byId(favorites);
		case 'all-tv':
			return channels.filter((c) => !c.radio && c.source !== 'iptv');
		case 'all-radio':
			return channels.filter((c) => c.radio && c.source !== 'iptv');
		case 'all-iptv':
			return channels.filter((c) => c.source === 'iptv');
		case 'src-sat':
			return channels.filter((c) => c.source === 'sat' && !c.radio);
		case 'src-cable':
			return channels.filter((c) => c.source === 'cable');
		case 'src-terrestrial':
			return channels.filter((c) => c.source === 'terrestrial');
		case 'src-iptv':
			return channels.filter((c) => c.source === 'iptv');
	}
	const u = userBouquets.find((b) => b.id === id);
	if (u) return byId(u.ids);
	throw new ApiError(404, 'no-such-bouquet', id);
}

/* --------------------------------------------------------------------- EPG */

const TITLES: Record<Genre, string[]> = {
	public: ['Tagesschau', 'Tatort', 'Rote Rosen', 'Sturm der Liebe', 'Brisant', 'Wer weiß denn sowas?', 'In aller Freundschaft', 'heute journal', 'Der Bergdoktor', 'SOKO Wismar', 'Die Rosenheim-Cops', 'Markus Lanz', 'Lena Lorenz', 'Terra X'],
	private: ['Die Simpsons', 'Galileo', 'taff', "Grey's Anatomy", 'Das Supertalent', 'Shopping Queen', 'Die Höhle der Löwen', 'Unter uns', 'Explosiv', 'Navy CIS', 'Blaulicht Report', 'Hartz und herzlich', 'Spielfilm'],
	news: ['Nachrichten', 'Wirtschaft kompakt', 'Börse am Abend', 'Reportage', 'Das Interview', 'Wetter', 'Die Woche', 'Presseclub', 'Dokumentation'],
	sport: ['Fußball: 2. Bundesliga', 'Darts: Premier League', 'Tennis: ATP Finals', 'Snooker', 'Radsport', 'Motorsport Magazin', 'Volleyball', 'Sport Clips'],
	kids: ['Die Sendung mit der Maus', 'Löwenzahn', 'Peppa Wutz', 'logo!', 'Die Pfefferkörner', 'Biene Maja', 'Paw Patrol', 'Checker Tobi'],
	docu: ['Mythen der Geschichte', 'Expedition Erde', 'Moonshiners', 'Die Autoschrauber', 'Megastrukturen', 'Universum der Sterne', 'Goldrausch'],
	music: ['Deluxe Lounge', 'Top 40', 'Classic Hits', 'Live Session', 'Chillout', 'Konzert am Abend'],
	regional: ['Landesschau', 'Lokalzeit', 'Rundschau', 'Unser Land', 'Hallo Niedersachsen', 'Abendschau', 'Quizduell', 'Mord mit Aussicht'],
	culture: ['Kulturzeit', 'Metropolis', 'Arte Journal', 'Konzert: Berliner Philharmoniker', 'Spielfilm', 'Dokumentation', 'Karambolage', 'nano'],
};

const DESCR = [
	'Ein spannender Abend mit überraschenden Wendungen und starken Bildern.',
	'Die Redaktion blickt hinter die Kulissen und spricht mit Menschen, die sonst selten zu Wort kommen.',
	'Neue Folge: Zwischen Alltag und Ausnahmezustand müssen schnelle Entscheidungen getroffen werden.',
	'Aktuelle Berichte, Hintergründe und Analysen zu den Themen des Tages.',
	'Eine Reise zu den eindrucksvollsten Orten des Kontinents – in brillanter Bildqualität.',
];

const epgCache = new Map<string, EpgEvent[]>();

function hash(s: string): number {
	let h = 2166136261;
	for (let i = 0; i < s.length; ++i) h = Math.imul(h ^ s.charCodeAt(i), 16777619);
	return h >>> 0;
}

function eventsFor(channelId: string): EpgEvent[] {
	const cached = epgCache.get(channelId);
	if (cached) return cached;
	const genre = genreOf.get(channelId) ?? 'private';
	const titles = TITLES[genre];
	let rnd = hash(channelId);
	const next = () => (rnd = (Math.imul(rnd, 1103515245) + 12345) >>> 0) / 4294967296;
	const day0 = new Date();
	day0.setHours(0, 0, 0, 0);
	let t = Math.floor(day0.getTime() / 1000) - 24 * HOUR;
	const end = t + 8 * 24 * HOUR;
	const list: EpgEvent[] = [];
	let n = 0;
	t -= Math.floor(next() * 50) * MIN;
	while (t < end) {
		const dur = [15, 30, 30, 45, 45, 60, 60, 90, 105, 120][Math.floor(next() * 10)] * MIN;
		const title = titles[Math.floor(next() * titles.length)];
		list.push({
			id: `${channelId}:${n++}`,
			channelId,
			start: t,
			duration: dur,
			title,
			subtitle: next() > 0.5 ? `Folge ${1 + Math.floor(next() * 200)}` : undefined,
			description: DESCR[Math.floor(next() * DESCR.length)],
			genre: genre === 'sport' ? 'Sport' : genre === 'news' ? 'Nachrichten' : genre === 'kids' ? 'Kinder' : genre === 'docu' ? 'Dokumentation' : 'Unterhaltung',
			rating: next() > 0.8 ? 12 : undefined,
		});
		t += dur;
	}
	epgCache.set(channelId, list);
	return list;
}

/* --------------------------------------------------------- playback state */

let currentId = 'sat-t-1';
let volume = { volume: 42, muted: false };
const listeners = new Set<(e: ServerEvent) => void>();
const emit = (e: ServerEvent) => listeners.forEach((l) => l(e));

/* MOCK: the themes of backend/modules/theme/theme.cpp */
const THEMES: ThemeInfo[] = [
	{ id: 'evo', title: 'eVo', hint: 'Anthrazit und Eisblau', colors: ['#0b0d10', '#191d23', '#7cc4ff', '#b49cff'] },
	{ id: 'glut', title: 'Glut', hint: 'Warmes Dunkel, Bernstein und Koralle', colors: ['#110c0a', '#221a16', '#ffb45e', '#ff7a6b'] },
	{ id: 'nordlicht', title: 'Nordlicht', hint: 'Tiefes Petrol, Mint und Himmelblau', colors: ['#081010', '#142121', '#5ee6c0', '#6fb8ff'] },
	{ id: 'cupertino', title: 'Cupertino', hint: 'Schwarz und Systemblau, App-Kacheln wie auf dem Apple TV', colors: ['#000000', '#1c1c1e', '#0a84ff', '#5e5ce6'] },
	{ id: 'borg', title: 'Borg', hint: 'Grün auf Schwarz, eigenes Layout und Schrift', colors: ['#000000', '#061a0f', '#39ff6a', '#c2ff3d'] },
	{ id: 'steampunk', title: 'Steampunk', hint: 'Messing, Kupfer und Leder, gravierte Schrift und Zahnräder', colors: ['#130d09', '#251a12', '#d6aa60', '#c0703f'] },
	{ id: 'neutrino', title: 'Neutrino', hint: 'Wie das Neutrino der Box: Schwarz, Grau und Orange, Menüfenster und Infobar', colors: ['#000000', '#212121', '#fc6e12', '#9e9e9e'] },
];
// ?theme=<id> starts the mock in that theme
let theme = new URLSearchParams(location.search).get('theme') ?? 'evo';
let sleepAt: number | null = null;
const stbItems: StbProcItem[] = [
	{ id: 'aspect', group: 'video', label: 'Bildformat des Fernsehers', kind: 'choice', value: '16:9', default: '16:9', changed: false, choices: [{ value: '16:9', label: '16:9' }, { value: '4:3', label: '4:3' }] },
	{ id: 'policy', group: 'video', label: '4:3-Sendungen', kind: 'choice', value: 'panscan', default: 'panscan', changed: false, choices: [{ value: 'letterbox', label: 'Balken links und rechts' }, { value: 'panscan', label: 'Pan & Scan (oben/unten beschnitten)' }, { value: 'bestfit', label: 'Auf ganze Fläche strecken' }] },
	{ id: 'ac3', group: 'audio', label: 'Dolby Digital (AC3)', kind: 'choice', value: 'downmix', default: 'downmix', changed: false, choices: [{ value: 'downmix', label: 'Stereo-Downmix' }, { value: 'passthrough', label: 'Durchreichen (Bitstream)' }] },
	{ id: 'delay_pcm', group: 'audio', label: 'Tonverzögerung PCM', kind: 'range', value: 0, default: 0, changed: false, min: 0, max: 1000, step: 25, unit: 'ms' },
	{ id: 'brightness', group: 'enhance', label: 'Helligkeit', kind: 'range', value: 128, default: 128, changed: false, min: 0, max: 256, step: 8 },
];

let cec: CecSettings = { enabled: true, tvOn: true, tvOff: true, followTv: true, volume: 'box' };
const themeMods: Record<string, { text: number; titles: number }> = {};
const themeState = (): ThemeSettings => ({
	theme,
	...(themeMods[theme] ?? { text: 100, titles: 100 }),
	limits: { min: 80, max: 140, step: 5 },
	themes: THEMES,
});

/** MOCK: the public broadcasters on satellite signal an HbbTV start application */
function aitOf(ch: Channel): AitState {
	const apps: AitState['apps'] =
		ch.source === 'sat' && !ch.radio && genreOf.get(ch.id) === 'public'
			? [
					{
						orgId: '0x13',
						appId: 1,
						name: `${ch.name.replace(/ HD$/, '')} Mediathek`,
						names: { deu: `${ch.name.replace(/ HD$/, '')} Mediathek` },
						url: 'http://hbbtv.example/start/index.html',
						control: 'autostart',
						profile: 0,
						version: '1.2.1',
						visibility: 3,
						priority: 1,
						boundaries: ['http://hbbtv.example'],
					},
				]
			: [];
	return { channelId: ch.id, apps, autostart: apps[0]?.url ?? null };
}

function currentState(): Current {
	const ch = channels.find((c) => c.id === currentId) ?? null;
	return {
		channel: ch,
		state: ch ? (ch.source === 'iptv' ? 'iptv' : 'live') : 'none',
		problem: ch?.encrypted && ch.name.startsWith('RTLZWEI') ? 'scrambled' : undefined,
		ca: ch?.encrypted
			? ch.name.startsWith('RTLZWEI')
				? { caids: ['0x1830', '0x1843'], state: 'failed', via: 'OSCam' }
				: { caids: ['0x1830', '0x1843'], state: 'descrambling', via: 'OSCam', ecm: { caid: '0x1843', pid: '0x0657', provider: '000000', system: 'Nagravision', reader: 'local', from: 'local', hops: 0, ms: 312 } }
			: undefined,
		tuner: ch && ch.source !== 'iptv' ? 0 : undefined,
		hbbtv: ch ? aitOf(ch).apps : undefined,
		video: ch && !ch.radio ? { width: ch.hd ? 1920 : 720, height: ch.hd ? 1080 : 576, fps: 50, codec: ch.hd ? 'H.264' : 'MPEG-2' } : undefined,
		audio: {
			tracks: [
				{ id: 0, language: 'Deutsch', codec: 'Stereo' },
				{ id: 1, language: 'Deutsch', codec: 'Dolby Digital 5.1' },
				{ id: 2, language: 'Audiodeskription', codec: 'Stereo' },
			],
			selected: 0,
		},
	};
}

/* ------------------------------------------------- recordings and timers */

const recordings: Recording[] = [
	{ id: 'r1', title: 'Tatort', subtitle: 'Borowski und der gute Mensch', channelName: 'Das Erste HD', start: now() - 3 * 24 * HOUR, duration: 90 * MIN, size: 6.1e9, position: 0, description: 'Kommissar Borowski ermittelt in einem Fall, der ihn an seine Grenzen bringt.' },
	{ id: 'r2', title: 'Terra X', subtitle: 'Eine Erde – viele Welten', channelName: 'ZDF HD', start: now() - 5 * 24 * HOUR, duration: 45 * MIN, size: 3.2e9, position: 18 * MIN, description: 'Faszinierende Lebensräume zwischen Eis und Wüste.' },
	{ id: 'r3', title: 'Die Höhle der Löwen', channelName: 'VOX HD', start: now() - 8 * 24 * HOUR, duration: 120 * MIN, size: 8.4e9, position: 120 * MIN, description: 'Gründer präsentieren ihre Ideen.' },
	{ id: 'r4', title: 'Metropolis', channelName: 'arte HD', start: now() - 12 * 24 * HOUR, duration: 45 * MIN, size: 2.9e9, position: 0 },
	{ id: 'r5', title: 'heute journal', channelName: 'ZDF HD', start: now() - 1 * 24 * HOUR, duration: 30 * MIN, size: 1.8e9, position: 0 },
];

/* --------------------------------------------------- metadata (TMDB / TVDB)
 * MOCK: no provider is asked. Every title gets an invented entry with
 * placeholder people and generated artwork (SVG gradients with the title),
 * so the layout can be judged without API keys. */

const esc = (t: string) => t.replace(/[&<>"]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' })[c]!);
function art(title: string, w: number, h: number, label = true) {
	const x = hash(title);
	const h1 = x % 360;
	const h2 = (h1 + 40 + ((x >> 9) % 80)) % 360;
	const text = label
		? `<text x="50%" y="${h > w ? 82 : 70}%" fill="rgba(255,255,255,.85)" font-family="Inter Variable,sans-serif" font-weight="800" font-size="${Math.round(w / (h > w ? 9 : 16))}" text-anchor="middle">${esc(title)}</text>`
		: '';
	const svg = `<svg xmlns="http://www.w3.org/2000/svg" width="${w}" height="${h}" viewBox="0 0 ${w} ${h}"><defs><linearGradient id="g" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="hsl(${h1},45%,32%)"/><stop offset="1" stop-color="hsl(${h2},55%,12%)"/></linearGradient><radialGradient id="r" cx=".7" cy=".3" r=".6"><stop offset="0" stop-color="rgba(255,255,255,.22)"/><stop offset="1" stop-color="rgba(255,255,255,0)"/></radialGradient></defs><rect width="100%" height="100%" fill="url(#g)"/><rect width="100%" height="100%" fill="url(#r)"/>${text}</svg>`;
	return `data:image/svg+xml;charset=utf-8,${encodeURIComponent(svg)}`;
}
const PEOPLE = ['Anna Beispiel', 'Max Muster', 'Lena Probe', 'Tom Test', 'Mia Platzhalter', 'Jan Entwurf', 'Ida Vorlage', 'Paul Skizze'];
const MOVIES = new Set(['Metropolis']);
const SERIES_HINT = /tatort|terra x|soko|rosenheim|bergdoktor|freundschaft|lena lorenz|sturm der liebe|rote rosen|höhle der löwen/i;
const NO_META = /tagesschau|heute|journal|brisant|lanz|nachrichten|news|wetter|sport/i;
const pinned = new Map<string, MetaInfo>();

function mockMeta(title: string, subtitle?: string, variant = 0): MetaInfo {
	const x = hash(title + variant);
	const series = !MOVIES.has(title) && (SERIES_HINT.test(title) || x % 3 !== 0);
	const provider: MetaProvider = series && x % 2 ? 'tvdb' : 'tmdb';
	const cast = [0, 1, 2, 3, 4].map((i) => ({ name: PEOPLE[(x + i * 3) % PEOPLE.length], role: series ? `Rolle ${i + 1}` : `Figur ${String.fromCharCode(65 + i)}` }));
	return {
		provider,
		id: `${series ? 'series' : 'movie'}/${(x % 90000) + 1000}`,
		kind: series ? 'series' : 'movie',
		title: variant ? `${title} (${variant + 1})` : title,
		year: series ? 1990 + (x % 30) : 1930 + (x % 90),
		overview: `Platzhaltertext (Mock): So erscheint die Inhaltsangabe von ${provider === 'tmdb' ? 'TMDB' : 'TheTVDB'} zu „${title}“, sobald evod einen Schlüssel hat und einen Treffer findet.`,
		genres: series ? ['Krimi', 'Drama'].slice(0, 1 + (x % 2)) : ['Science-Fiction', 'Drama'],
		rating: 5 + (x % 45) / 10,
		votes: 100 + (x % 9000),
		runtime: series ? 45 + (x % 3) * 15 : 90 + (x % 60),
		poster: art(variant ? `${title} (${variant + 1})` : title, 300, 450),
		backdrop: art(`${title}-bd${variant}`, 1280, 720, false),
		episode: series ? { season: 1 + (x % 12), number: 1 + ((x >> 4) % 20), title: subtitle, aired: '2024-03-17' } : undefined,
		network: series ? 'Das Erste' : undefined,
		directors: [PEOPLE[(x + 5) % PEOPLE.length]],
		cast,
		match: variant ? 'fuzzy' : 'exact',
	};
}

let storage: StorageSettings = {
	dir: '',
	available: true,
	options: [{ path: '/media/sda1/evo', name: 'sda1' }],
	parts: [
		{ name: 'epg', title: 'TV-Programm', path: '/var/tuxbox/evo/epg', size: 31.7e6 },
		{ name: 'logos', title: 'Senderlogos', path: '/var/tuxbox/evo/logos', size: 3.3e6 },
		{ name: 'metadata', title: 'Film- & Serieninfos', path: '/var/tuxbox/evo/metadata/cache', size: 7.5e6 },
	],
};

let metaSettings: MetaSettings = {
	tmdb: { enabled: true, hasKey: true, status: 'ok' },
	tvdb: { enabled: true, hasKey: false, hasPin: false },
	language: 'de',
	seriesProvider: 'tvdb',
	autoRecordings: true,
	showInEpg: true,
	cacheDays: 30,
	cacheSize: 38.2e6,
};

/* ---------------------------------------------------------------- modules
 * MOCK: the module set of docs/MODULES.md. Test removal in the browser:
 *   ?modules=-iptv,-ca-softcam   not installed
 *   ?off=weather                 installed, switched off
 * Dependencies resolve like evod's module host does. */

const MODULE_TABLE: [string, string, string[], string[], string[]][] = [
	// name, title, depends, uses, features
	['player', 'Wiedergabe (libstb-hal)', [], [], ['player']],
	['storage', 'Speicherort', [], [], ['storage']],
	['logos', 'Senderlogos', [], ['storage'], ['channel-logos']],
	['channels', 'Senderlisten', [], ['logos'], ['channel-lists', 'favorites']],
	['dvb', 'Live-TV (DVB-S/S2, DVB-C, DVB-T/T2)', ['player', 'channels'], ['epg'], ['live-tv', 'tuners', 'scan', 'sat', 'cable', 'terrestrial', 'unicable', 'positioner', 'fbc']],
	['iptv', 'IPTV (M3U, XMLTV)', ['player', 'channels'], ['epg', 'logos'], ['iptv']],
	['epg', 'TV-Programm (EIT, XMLTV)', ['channels'], ['dvb', 'iptv', 'storage'], ['epg', 'xmltv']],
	['ca-softcam', 'Softcams (DVBAPI)', ['dvb'], [], ['softcam']],
	['ca-ci', 'CI-Module', ['dvb'], [], ['ci']],
	['recordings', 'Aufnahmen und Timer', ['player'], ['dvb', 'iptv', 'epg'], ['recordings', 'timers']],
	['media', 'Mediathek', ['player'], [], ['media']],
	['metadata', 'Film- & Serieninfos (TMDB, TheTVDB)', [], ['epg', 'recordings', 'media', 'storage'], ['tmdb', 'tvdb']],
	['weather', 'Wetter', [], [], ['weather']],
	['ait', 'HbbTV-Anwendungen (AIT)', [], ['dvb'], ['hbbtv']],
	['theme', 'Farbschemata', [], [], ['themes']],
	['stbproc', 'Bild & Ton der Box (/proc/stb)', [], [], ['stbproc']],
	['tunershare', 'Tuner-Sharing im Heimnetz', ['dvb'], ['channels'], ['tunershare']],
	['waiputv', 'waipu.tv', ['player', 'channels'], ['dvb', 'epg', 'logos'], ['waiputv']],
	['listupdate', 'Senderlisten aus dem Internet', ['channels'], [], ['list-update']],
	['system', 'System (Standby, Ein/Aus, Uhrzeit)', [], [], ['standby', 'power']],
	['multiboot', 'Multiboot (Image beim Start wählen)', [], [], ['multiboot']],
	['help', 'Hilfe', [], [], ['help']],
	['network', 'Netzwerk', [], [], ['network']],
	['update', 'Updates', [], [], ['update']],
];

const query = typeof location !== 'undefined' ? new URLSearchParams(location.search) : new URLSearchParams();
const notInstalled = new Set((query.get('modules') ?? '').split(',').filter((x) => x.startsWith('-')).map((x) => x.slice(1)));
let switchedOff = new Set((query.get('off') ?? '').split(',').filter(Boolean));
const pendingRestart = new Set<string>();

function resolveModules(): Modules {
	const installed = MODULE_TABLE.filter(([n]) => !notInstalled.has(n));
	const byName = new Map(installed.map((m) => [m[0], m]));
	const state = new Map<string, { state: ModuleStatus['state']; reason?: string }>();
	const visit = (name: string): boolean => {
		const done = state.get(name);
		if (done) return done.state === 'running';
		const m = byName.get(name)!;
		if (switchedOff.has(name)) {
			state.set(name, { state: 'disabled', reason: 'In den Einstellungen ausgeschaltet' });
			return false;
		}
		for (const d of m[2]) {
			if (!byName.has(d) || !visit(d)) {
				const why = !byName.has(d) ? ' (nicht installiert)' : switchedOff.has(d) ? ' (ausgeschaltet)' : ' (startet nicht)';
				state.set(name, { state: 'missing-dependency', reason: `Braucht das Modul „${d}“${why}` });
				return false;
			}
		}
		state.set(name, { state: 'running' });
		return true;
	};
	installed.forEach(([n]) => visit(n));
	const modules: ModuleStatus[] = installed.map(([name, title, depends, uses, features]) => ({
		name,
		title,
		version: '0.1 (Mock)',
		...state.get(name)!,
		source: `/usr/lib/evo/modules/${name}.so`,
		restartRequired: pendingRestart.has(name),
		depends,
		uses,
		features,
	}));
	const features = [...new Set(modules.filter((m) => m.state === 'running').flatMap((m) => m.features))];
	return { modules, features };
}

let timers: Timer[] = [
	{ id: 't1', type: 'record', channelId: 'sat-t-1', channelName: 'Das Erste HD', title: 'Tatort', start: now() + 2 * 24 * HOUR, end: now() + 2 * 24 * HOUR + 90 * MIN, repeat: 'weekly', state: 'scheduled' },
	{ id: 't2', type: 'zap', channelId: 'sat-t-2', channelName: 'ZDF HD', title: 'heute journal', start: now() + 5 * HOUR, end: now() + 5 * HOUR + 30 * MIN, repeat: 'weekdays', state: 'scheduled' },
];

/* ------------------------------------------------------------------- IPTV */

let pip: PipState = {
	active: false,
	position: 'top-right',
	size: 'medium',
	window: { x: 444, y: 32, width: 240, height: 192, planeWidth: 720, planeHeight: 576 },
};
let playlists: Playlist[] = [
	{ id: 'pl-1', name: 'Demo-Playlist (Mock)', kind: 'url', location: 'https://example.invalid/demo.m3u8', epgUrl: 'https://example.invalid/epg.xml.gz', autoUpdate: 'daily', updated: now() - 6 * HOUR, channelCount: IPTV.length, groups: ['News', 'Sport', 'Doku', 'Regional', 'Musik'], status: 'ok' },
	{ id: 'pl-2', name: 'Lokale Liste', kind: 'file', location: '/media/hdd/iptv/sender.m3u', autoUpdate: 'off', updated: now() - 40 * 24 * HOUR, channelCount: 0, groups: [], status: 'error', error: 'Datei nicht gefunden' },
];

/* ----------------------------------------------------------- tuner sharing */

let multiboot: MultibootStatus = {
	current: 3,
	next: 3,
	mode: '12',
	nextMode: '12',
	slots: [
		{ number: 1, empty: false, name: 'TANGOS', version: 'rev20164', date: '2021-09-17', modes: ['1', '12'] },
		{ number: 2, empty: false, name: 'openATV', version: '7.6', date: '2026-11-08', modes: ['1', '12'] },
		{ number: 3, empty: false, name: 'NI', version: '2026.12.149', date: '2026-12-10', modes: ['1', '12'] },
		{ number: 4, empty: true, name: '', version: '', modes: ['1', '12'] },
	],
};

let listUpdate: ListUpdateStatus = {
	source: 'horsti58/lua-data',
	mode: 'merge',
	checked: now(),
	busy: '',
	date: '2026-12-01',
	positions: [
		{ id: '9.0E', position: 90, selected: false, update: false },
		{ id: '13.0E', position: 130, selected: true, installed: now() - 40 * 24 * HOUR, date: '2026-11-01', update: true },
		{ id: '16.0E', position: 160, selected: false, update: false },
		{ id: '19.2E', position: 192, selected: true, installed: now() - 3 * 24 * HOUR, date: '2026-12-01', update: false },
		{ id: '23.5E', position: 235, selected: false, update: false },
		{ id: '28.2E', position: 282, selected: false, update: false },
	],
};

let waipu: WaipuStatus = {
	hasUser: false,
	hasPassword: false,
	loggedIn: false,
	subscription: '',
	cdm: false,
	wvDevice: '',
	wvDeviceOk: false,
	wvDevices: ['/var/tuxbox/evo/waiputv/device.wvd'],
	epg: true,
	favoritesOnly: true,
	epgDetails: false,
	channels: 0,
	favorites: 0,
	updated: 0,
	epgUpdated: 0,
};

let tunerShare: TunerShareStatus = {
	id: 'a1b2c3d4e5f60718',
	name: 'wohnzimmer',
	model: 'hd51',
	version: '26.12.1',
	share: true,
	use: true,
	vtuner: true,
	tuners: [
		{ tuner: 0, name: 'Tuner A · AVL6211', state: 'live', offered: true, types: ['DVB-S2'], satellites: [192] },
		{ tuner: 1, name: 'Tuner B · AVL6211', state: 'idle', offered: true, types: ['DVB-S2'], satellites: [192, 130] },
	],
	boxes: [
		{ id: '0f1e2d3c4b5a6978', name: 'kueche', online: true, paired: true, client: true, use: true, pinWanted: false, model: 'hd60', version: '26.12.1', address: '192.168.178.130', share: true, lastSeen: 2, tuners: [{ tuner: 0, name: 'Tuner A · Si2166', types: ['DVB-S2'], satellites: [192, 235], free: true, inUse: false }] },
		{ id: '99aa88bb77cc66dd', name: 'schlafzimmer', online: true, paired: false, client: false, use: true, pinWanted: false, model: 'vusolo4k', version: '26.12.1', address: '192.168.178.140', share: true, lastSeen: 4, tuners: [] },
	],
	clients: [{ id: '0f1e2d3c4b5a6978', name: 'kueche', online: true, tuners: [1], system: 'evo', address: '192.168.178.130' }],
	pairRequests: [],
};

/* ------------------------------------------------------------ tuners, scan */

const LOCKED = { locked: true, strength: 82, snr: 71, ber: 0 };

/* ?tuners=fbc: an FBC box (two roots, six links, as a DM900 FBC) plus a
 * DVB-C/T2 USB stick on adapter 1; one link runs as a single-cable twin on root 2 */
function fbcTuners(): Tuner[] {
	const t: Tuner[] = [];
	for (let i = 0; i < 8; i++) {
		const root = i < 2;
		const fbc = { setId: 0, root, number: root ? i + 1 : i - 1 };
		const name = `Tuner ${String.fromCharCode(65 + i)} · DVB-S2 FBC`;
		const config: Tuner['config'] =
			i === 0
				? { mode: 'sat', switch: 'diseqc-1.0', repeats: 0, lnbs: [{ input: 0, satellite: 192, lnb: 'universal' }, { input: 1, satellite: 130, lnb: 'universal' }] }
				: i === 1
					? { mode: 'sat', switch: 'unicable', unicable: { userBand: 1, frequency: 1210, positions: 1 }, lnbs: [{ input: 0, satellite: 192, lnb: 'universal' }] }
					: i === 7
						? { mode: 'loop', fbcLink: 'twin', loopFrom: 1, switch: 'unicable', unicable: { userBand: 2, frequency: 1420, positions: 1 }, lnbs: [{ input: 0, satellite: 192, lnb: 'universal' }] }
						: { mode: 'loop', fbcLink: 'auto', lnbs: [] };
		t.push({ index: i, adapter: 0, frontend: i, name, types: ['DVB-S2'], state: i === 0 ? 'live' : i === 3 ? 'recording' : 'idle', config, fbc, signal: i === 0 ? LOCKED : undefined });
	}
	t.push({ index: 8, adapter: 1, frontend: 0, name: 'USB-Tuner · DVB-C/T2', types: ['DVB-C', 'DVB-T2'], state: 'idle', config: { mode: 'cable', lnbs: [] } });
	return t;
}

const tuners: Tuner[] =
	query.get('tuners') === 'fbc'
		? fbcTuners()
		: [
				{ index: 0, adapter: 0, frontend: 0, name: 'Tuner A · DVB-S2', types: ['DVB-S2'], state: 'live', config: { mode: 'sat', switch: 'diseqc-1.0', repeats: 0, lnbs: [{ input: 0, satellite: 192, lnb: 'universal' }, { input: 1, satellite: 130, lnb: 'universal' }] }, signal: LOCKED },
				{ index: 1, adapter: 0, frontend: 1, name: 'Tuner B · DVB-S2', types: ['DVB-S2'], state: 'idle', config: { mode: 'loop', lnbs: [], loopFrom: 0 } },
			];

let scan: ScanStatus = { running: false, progress: 0, tv: 0, radio: 0, found: [] };
let scanTimer: number | undefined;

let softcams: Softcam[] = [
	{ id: 'oscam', name: 'OSCam', version: '11884', running: true, active: true, connected: true, webif: 'http://192.168.178.65:8888' },
	{ id: 'ncam', name: 'NCam', version: 'V15.3', running: false, active: false, connected: false },
];

// ?lang=en starts the mock in English
let system: SystemSettings = {
	language: typeof location !== 'undefined' && new URLSearchParams(location.search).get('lang') === 'en' ? 'en' : 'de',
	timezone: 'Europe/Berlin',
	resolution: '1080p50',
	videoMode: '1080p50',
	autoFrameRate: false,
	resolutions: ['720p50', '720p', '1080i50', '1080i', '1080p24', '1080p25', '1080p30', '1080p50', '1080p', '2160p24', '2160p25', '2160p30', '2160p50', '2160p'].map((mode) => ({
		mode,
		tv: !['2160p50', '2160p'].includes(mode),
	})),
	aspect: '16:9',
	aspectMode: 'letterbox',
	audioDigital: 'passthrough',
	audioLanguage: 'deu',
	preferAc3: false,
	subtitleLanguage: 'off',
	infobarSeconds: 5,
	zapDigitsSeconds: 2,
};

// a CAM in slot 1 (mock): its menu and a PIN question
let ciSlots: CiSlot[] = [{ slot: 0, present: true, ready: true, name: 'AlphaCrypt Classic', caids: ['0500', '1702'] }];
let ciSettings: CiSettings = { mode: 'auto' };
let channelSettings: ChannelSettings = { autoUpdate: true, autoRemove: false, gone: 1, last: { at: now() - 5 * HOUR, transponders: 86, added: 2, updated: 3, moved: 0, removed: 0 } };
let epgSettings: EpgSettings = { sources: { dvb: true, xmltv: true }, xmltvUrls: ['https://example.invalid/epg.xml.gz'], days: 7, updateHours: 12, updated: now() - 3 * HOUR };

let network: NetworkConfig = { interface: 'eth0', dhcp: true, address: '192.168.178.65', netmask: '255.255.255.0', gateway: '192.168.178.1', dns: ['192.168.178.1'], hostname: 'hd51', mac: '00:1D:EC:0C:4A:22', connected: true };

/* ---------------------------------------------------------------- backend */

export function createMock(): Backend {
	return {
		kind: 'mock',
		sources: () =>
			delay(
				(['sat', 'cable', 'terrestrial', 'iptv'] as const).map((source) => ({
					source,
					channels: channels.filter((c) => c.source === source && !c.radio).length,
					available: source !== 'cable' || true,
				})),
			),
		bouquets(m) {
			const mode = typeof m === 'boolean' ? (m ? 'radio' : 'tv') : m;
			if (mode === 'iptv')
				return delay<Bouquet[]>([
					{ id: 'src-iptv', name: 'IPTV', kind: 'iptv', source: 'iptv', radio: false, count: bouquetChannels('src-iptv').length },
					{ id: 'all-iptv', name: 'Alle IPTV-Sender', kind: 'all', source: 'iptv', radio: false, count: bouquetChannels('all-iptv').length },
				]);
			const list: Bouquet[] = mode === 'radio'
				? [{ id: 'all-radio', name: 'Alle Radiosender', kind: 'all', radio: true, count: bouquetChannels('all-radio').length }]
				: [
						{ id: 'fav', name: 'Favoriten', kind: 'favorites', radio: false, count: favorites.length },
						{ id: 'src-sat', name: 'Satellit', kind: 'provider', source: 'sat', radio: false, count: bouquetChannels('src-sat').length },
						{ id: 'src-cable', name: 'Kabel', kind: 'provider', source: 'cable', radio: false, count: bouquetChannels('src-cable').length },
						{ id: 'src-terrestrial', name: 'DVB-T2', kind: 'provider', source: 'terrestrial', radio: false, count: bouquetChannels('src-terrestrial').length },
						...userBouquets.map((u) => ({ id: u.id, name: u.name, kind: 'user' as const, radio: false, count: u.ids.length })),
						{ id: 'all-tv', name: 'Alle Sender', kind: 'all', radio: false, count: bouquetChannels('all-tv').length },
					];
			return delay(list);
		},
		channels: (id) => delay(bouquetChannels(id)),
		channel(id) {
			const c = channels.find((x) => x.id === id);
			return c ? delay(c) : Promise.reject(new ApiError(404, 'no-such-channel', id));
		},
		logoUrl: () => undefined,
		async setFavorites(ids) {
			favorites = [...ids];
			await delay(null, 60);
		},
		async moveChannel(bq, ch, to) {
			const list = bq === 'fav' ? favorites : userBouquets.find((u) => u.id === bq)?.ids;
			if (!list) throw new ApiError(409, 'read-only', 'Diese Liste kann nicht sortiert werden');
			const from = list.indexOf(ch);
			if (from >= 0) {
				list.splice(from, 1);
				list.splice(Math.max(0, Math.min(to, list.length)), 0, ch);
			}
			await delay(null, 60);
		},
		async removeChannel(bq, ch) {
			if (bq === 'fav') favorites = favorites.filter((x) => x !== ch);
			else {
				const u = userBouquets.find((b) => b.id === bq);
				if (!u) throw new ApiError(409, 'read-only', 'Aus dieser Liste kann nichts gelöscht werden');
				u.ids = u.ids.filter((x) => x !== ch);
			}
			await delay(null, 60);
		},
		async setBouquetOrder(ids) {
			userBouquets.sort((a, b) => {
				const r = (x: string) => (ids.indexOf(x) < 0 ? ids.length : ids.indexOf(x));
				return r(a.id) - r(b.id);
			});
			await delay(null, 60);
		},
		async renameBouquet(bq, name) {
			const u = userBouquets.find((b) => b.id === bq);
			if (!u) throw new ApiError(409, 'read-only', 'Diese Liste kann nicht umbenannt werden');
			u.name = name;
			await delay(null, 60);
		},

		current: () => delay(currentState(), 60),
		// the module's own texts (the mock has no evod to ask)
		help: (lang) => {
			const all = helpTexts as Record<string, { topics: HelpTexts['topics'] }>;
			return delay({ lang, topics: { ...all.de.topics, ...(all[lang]?.topics ?? {}) } });
		},
		themeSettings: () => delay(themeState()),
		sleepTimer: () => delay({ at: sleepAt }),
		async setSleep(x) {
			sleepAt = x.off ? null : (x.at ?? Math.floor(Date.now() / 1000) + (x.minutes ?? 0) * 60);
			emit({ type: 'sleep', at: sleepAt });
			return delay({ at: sleepAt });
		},
		stbProc: () => delay({ items: stbItems.map((i) => ({ ...i })) }),
		async setStbProc(c) {
			for (const i of stbItems)
				if ('reset' in c || (i.id in c && (c as Record<string, unknown>)[i.id] === null)) Object.assign(i, { value: i.default, changed: false });
				else if (i.id in c) Object.assign(i, { value: (c as Record<string, string | number>)[i.id], changed: true });
			return delay({ items: stbItems.map((i) => ({ ...i })) });
		},
		cecSettings: () => delay({ ...cec }),
		async setCec(c) {
			cec = { ...cec, ...c };
			emit({ type: 'cec', ...cec });
			return delay({ ...cec });
		},
		cecVolume: () => delay(undefined),
		async setTheme(c) {
			if (c.theme !== undefined && !THEMES.some((t) => t.id === c.theme)) throw new ApiError(400, 'unknown-theme', c.theme);
			for (const v of [c.text, c.titles])
				if (v !== undefined && (v < 80 || v > 140 || v % 5)) throw new ApiError(400, 'bad-scale', '80 bis 140 in Schritten von 5');
			if (c.theme !== undefined) theme = c.theme;
			const m = (themeMods[theme] ??= { text: 100, titles: 100 });
			if (c.text !== undefined) m.text = c.text;
			if (c.titles !== undefined) m.titles = c.titles;
			emit({ type: 'theme', theme, ...m });
			return delay(themeState());
		},
		hbbtvStop: () => delay(undefined),
		ait: () => {
			const ch = channels.find((c) => c.id === currentId);
			return delay(ch ? aitOf(ch) : { channelId: '', apps: [], autostart: null });
		},
		async zap(id) {
			if (!channels.find((c) => c.id === id)) throw new ApiError(404, 'no-such-channel', id);
			currentId = id;
			const c = currentState();
			setTimeout(() => emit({ type: 'zap', current: c }), 10);
			return delay(c, 180);
		},
		async zapRelative(step) {
			const cur = channels.find((c) => c.id === currentId)!;
			const list = channels.filter((c) => c.radio === cur.radio && c.source === cur.source);
			const i = list.findIndex((c) => c.id === currentId);
			const next = list[(i + step + list.length) % list.length];
			return this.zap(next.id);
		},
		playRecording: () => delay(undefined),
		stopPlayback: () => delay(undefined),
		playHdmiIn: () => delay(undefined),
		playUrl: () => Promise.reject(new ApiError(501, 'mock', 'Wiedergabe gibt es nur auf dem Receiver')),
		playback: () => delay({ active: false }),
		playbackControl: () => delay({ active: false }),
		seek: () => delay({ active: false }),
		videoWindow: () => delay(undefined, 20),
		volume: () => delay(volume, 30),
		async setVolume(v) {
			volume = { volume: Math.max(0, Math.min(100, v.volume ?? volume.volume)), muted: v.muted ?? volume.muted };
			emit({ type: 'volume', ...volume });
			return delay(volume, 20);
		},
		selectAudio: () => delay(undefined),

		nowNext(ids) {
			const t = now();
			return delay(
				ids.map((id) => {
					const ev = eventsFor(id);
					const i = ev.findIndex((e) => e.start <= t && e.start + e.duration > t);
					return { channelId: id, now: ev[i], next: ev[i + 1] };
				}),
				90,
			);
		},
		events: (id, from, to) => delay(eventsFor(id).filter((e) => e.start + e.duration > from && e.start < to)),
		grid(ids, from, to) {
			const out: Record<string, EpgEvent[]> = {};
			for (const id of ids) out[id] = eventsFor(id).filter((e) => e.start + e.duration > from && e.start < to);
			return delay(out, 150);
		},
		searchEpg(query) {
			const ql = query.trim().toLowerCase();
			if (!ql) return delay([]);
			const t = now();
			const hits: EpgEvent[] = [];
			for (const c of channels) {
				if (c.radio) continue;
				for (const e of eventsFor(c.id)) {
					if (e.start + e.duration < t) continue;
					if (e.title.toLowerCase().includes(ql)) hits.push(e);
				}
			}
			hits.sort((a, b) => a.start - b.start);
			return delay(hits.slice(0, 60), 250);
		},

		recordings: () => delay(recordings),
		async deleteRecording(id) {
			const i = recordings.findIndex((r) => r.id === id);
			if (i >= 0) recordings.splice(i, 1);
			emit({ type: 'recordings' });
			await delay(null);
		},
		media(path) {
			const tree: Record<string, MediaEntry[]> = {
				'': [
					{ name: 'Festplatte', path: '/media/hdd', kind: 'dir' },
					{ name: 'USB-Stick', path: '/media/usb', kind: 'dir' },
				],
				'/media/hdd': [
					{ name: 'movie', path: '/media/hdd/movie', kind: 'dir' },
					{ name: 'music', path: '/media/hdd/music', kind: 'dir' },
					{ name: 'Urlaub 2026.mkv', path: '/media/hdd/Urlaub 2026.mkv', kind: 'video', size: 2.4e9, mtime: now() - 90 * 24 * HOUR },
				],
				'/media/hdd/movie': [
					{ name: 'Big Buck Bunny.mp4', path: '/media/hdd/movie/Big Buck Bunny.mp4', kind: 'video', size: 0.7e9, mtime: now() - 400 * 24 * HOUR },
					{ name: 'Sintel.mkv', path: '/media/hdd/movie/Sintel.mkv', kind: 'video', size: 1.1e9, mtime: now() - 380 * 24 * HOUR },
				],
				'/media/hdd/music': [{ name: 'Konzert.flac', path: '/media/hdd/music/Konzert.flac', kind: 'audio', size: 0.3e9 }],
				'/media/usb': [],
			};
			const entries = tree[path];
			if (!entries) return Promise.reject(new ApiError(404, 'no-such-path', `${path} gibt es nicht`));
			const parent = path ? (path.split('/').slice(0, -1).join('/') === '/media' ? '' : path.split('/').slice(0, -1).join('/')) : undefined;
			return delay({ path, parent, entries });
		},
		playFile: () => delay(undefined),
		timers: () => delay(timers),
		async addTimer(t) {
			const ch = channels.find((c) => c.id === t.channelId)!;
			const timer: Timer = { ...t, id: `t${Date.now()}`, channelName: ch.name, state: 'scheduled' };
			timers = [...timers, timer].sort((a, b) => a.start - b.start);
			emit({ type: 'timers' });
			return delay(timer);
		},
		async deleteTimer(id) {
			timers = timers.filter((t) => t.id !== id);
			emit({ type: 'timers' });
			await delay(null);
		},
		startTimeshift: () => Promise.reject(new ApiError(409, 'timeshift', 'Timeshift gibt es in der Vorschau nicht')),
		stopTimeshift: () => delay(undefined),
		async recordNow() {
			const ch = channels.find((c) => c.id === currentId)!;
			const ev = eventsFor(ch.id).find((e) => e.start <= now() && e.start + e.duration > now());
			timers = [{ id: `t${Date.now()}`, type: 'record', channelId: ch.id, channelName: ch.name, title: ev?.title ?? ch.name, start: now(), end: ev ? ev.start + ev.duration : now() + HOUR, repeat: 'once', state: 'running' }, ...timers];
			emit({ type: 'timers' });
			await delay(null);
		},

		neutrinoImportInfo: () => delay({ from: '/var/tuxbox/config/zapit', available: true, modified: now() - 86400, imported: now() - 3 * 86400, mode: 'first', channels: channels.length, lists: 12 }),
		importFromNeutrino: (part, mode) => delay(part === 'channels' ? { mode, channels: channels.length, lists: 12, channelsAdded: mode === 'merge' ? 3 : 0 } : { mode }, 400),

		frontpanel: () => delay({ kind: 'text' as const }),
		frontpanelShow: () => delay(undefined),
		multiboot: () => delay(multiboot),
		async selectSlot(slot, mode) {
			multiboot = { ...multiboot, next: slot, nextMode: mode ?? multiboot.mode };
			return delay(multiboot);
		},
		listUpdate: () => delay(listUpdate),
		async setListUpdate({ positions, mode }) {
			listUpdate = { ...listUpdate, mode: mode ?? listUpdate.mode, positions: listUpdate.positions.map((p) => (positions ? { ...p, selected: positions.includes(p.id) } : p)) };
			return delay(listUpdate);
		},
		checkListUpdate: () => delay(listUpdate),
		async installListUpdate() {
			listUpdate = { ...listUpdate, busy: 'install', result: undefined };
			setTimeout(() => {
				listUpdate = {
					...listUpdate,
					busy: '',
					result: { added: 214, updated: 37, removed: listUpdate.mode === 'replace' ? 58 : 0, listsAdded: 3 },
					positions: listUpdate.positions.map((p) => (p.selected ? { ...p, installed: now(), date: listUpdate.date, update: false } : p)),
				};
				emit({ type: 'listupdate' });
			}, 2000);
			return delay(listUpdate);
		},
		waipu: () => delay(waipu),
		async setWaipu({ user, password, ...c }) {
			waipu = { ...waipu, ...c };
			if (user !== undefined) waipu.hasUser = !!user;
			if (password !== undefined) waipu.hasPassword = !!password;
			if (c.wvDevice !== undefined) waipu.wvDeviceOk = !!c.wvDevice;
			return delay(waipu);
		},
		async waipuLogin() {
			waipu = { ...waipu, pairing: { code: 'ABCD-1234', url: 'https://app.waipu.tv/anmelden', link: 'https://app.waipu.tv/anmelden?user_code=ABCD-1234&utm_source=device-flow-init&utm_medium=qr', expires: now() + 300 } };
			window.setTimeout(() => {
				if (!waipu.pairing) return;
				waipu = { ...waipu, pairing: undefined, loggedIn: true, subscription: 'Perfect Plus', channels: 237, favorites: 24, updated: now(), epgUpdated: now() };
				emit({ type: 'waiputv' });
			}, 6000);
			return delay(waipu);
		},
		async waipuCancelLogin() {
			waipu = { ...waipu, pairing: undefined };
			return delay(waipu);
		},
		async waipuSignOut() {
			waipu = { ...waipu, hasUser: false, hasPassword: false, loggedIn: false, subscription: '', channels: 0, favorites: 0, updated: 0, epgUpdated: 0 };
			return delay(waipu);
		},
		waipuRefresh: () => delay(waipu),
		tunerShare: () => delay(tunerShare),
		async setTunerShare(c) {
			tunerShare = {
				...tunerShare,
				...(c.share !== undefined ? { share: c.share } : {}),
				...(c.use !== undefined ? { use: c.use } : {}),
				...(c.name !== undefined ? { name: c.name } : {}),
				tuners: c.offer ? tunerShare.tuners.map((t) => ({ ...t, offered: c.offer!.includes(t.tuner) })) : tunerShare.tuners,
			};
			return delay(tunerShare);
		},
		async pairBox(id) {
			tunerShare = { ...tunerShare, boxes: tunerShare.boxes.map((b) => (b.id === id ? { ...b, pinWanted: true } : b)) };
			return delay(tunerShare);
		},
		async pairPin(id, pin) {
			if (pin !== '123456') throw new ApiError(403, 'pin-refused', 'falsche PIN (Mock: 123456)');
			tunerShare = { ...tunerShare, boxes: tunerShare.boxes.map((b) => (b.id === id ? { ...b, pinWanted: false, paired: true } : b)) };
			return delay(tunerShare);
		},
		async useBox(id, use) {
			tunerShare = { ...tunerShare, boxes: tunerShare.boxes.map((b) => (b.id === id ? { ...b, use } : b)) };
			return delay(tunerShare);
		},
		async forgetBox(id) {
			tunerShare = { ...tunerShare, boxes: tunerShare.boxes.map((b) => (b.id === id ? { ...b, paired: false } : b)) };
			await delay(null);
		},
		async revokeClient(id) {
			tunerShare = { ...tunerShare, clients: tunerShare.clients.filter((c) => c.id !== id), boxes: tunerShare.boxes.map((b) => (b.id === id ? { ...b, client: false } : b)) };
			await delay(null);
		},

		// picture in picture: the state only (no second picture in a browser)
		pip: () => delay(pip),
		async startPip(id) {
			const ch = channels.find((c) => c.id === (id ?? currentId));
			if (!ch) throw new ApiError(404, 'not-found', 'Sender nicht gefunden');
			if (ch.radio) throw new ApiError(400, 'unsupported', 'Radiosender haben kein Bild');
			pip = { ...pip, active: true, channel: { id: ch.id, name: ch.name, number: ch.number }, problem: undefined };
			emit({ type: 'pip', ...pip });
			return delay(pip);
		},
		async stopPip() {
			pip = { ...pip, active: false, channel: undefined };
			emit({ type: 'pip', ...pip });
			return delay(pip);
		},
		async swapPip() {
			if (!pip.active || !pip.channel) throw new ApiError(409, 'inactive', 'Bild im Bild ist aus');
			const live = channels.find((c) => c.id === currentId);
			const target = pip.channel.id;
			if (live) pip = { ...pip, channel: { id: live.id, name: live.name, number: live.number } };
			emit({ type: 'pip', ...pip });
			await this.zap(target);
			return delay(pip);
		},
		async setPip(s) {
			pip = { ...pip, ...s };
			emit({ type: 'pip', ...pip });
			return delay(pip);
		},

		playlists: () => delay(playlists),
		async addPlaylist(p) {
			if (!/^https?:\/\//.test(p.location) && p.kind === 'url') throw new ApiError(400, 'bad-url', 'Die Adresse muss mit http:// oder https:// beginnen');
			const pl: Playlist = { ...p, id: `pl-${Date.now()}`, channelCount: 0, groups: [], status: 'updating' };
			playlists = [...playlists, pl];
			setTimeout(() => {
				const done: Playlist = { ...pl, status: 'ok', channelCount: 24, groups: ['Allgemein', 'News'], updated: now() };
				playlists = playlists.map((x) => (x.id === pl.id ? done : x));
				emit({ type: 'playlist', playlist: done });
			}, 1800);
			return delay(pl);
		},
		async updatePlaylist(id, p) {
			playlists = playlists.map((x) => (x.id === id ? { ...x, ...p } : x));
			return delay(playlists.find((x) => x.id === id)!);
		},
		async deletePlaylist(id) {
			playlists = playlists.filter((x) => x.id !== id);
			await delay(null);
		},
		async refreshPlaylist(id) {
			playlists = playlists.map((x) => (x.id === id ? { ...x, status: 'updating', error: undefined } : x));
			setTimeout(() => {
				playlists = playlists.map((x) =>
					x.id === id ? (x.kind === 'file' ? { ...x, status: 'error', error: 'Datei nicht gefunden' } : { ...x, status: 'ok', updated: now() }) : x,
				);
				emit({ type: 'playlist', playlist: playlists.find((x) => x.id === id)! });
			}, 1500);
			return delay(playlists.find((x) => x.id === id)!);
		},
		playlistChannels: (id) => delay(channels.filter((c) => c.playlistId === id)),

		tuners: () => delay(tuners),
		async setTunerConfig(i, c) {
			tuners[i] = { ...tuners[i], config: c };
			return delay(tuners[i]);
		},
		satellites: () =>
			delay([
				{ position: 192, name: 'Astra 1KR/1L/1M/1N' },
				{ position: 130, name: 'Hot Bird 13B/13C/13E' },
				{ position: 235, name: 'Astra 3B/3C' },
				{ position: 282, name: 'Astra 2E/2F/2G' },
				{ position: 90, name: 'Eutelsat 9B' },
				{ position: -8, name: 'Thor 5/6/7' },
			]),
		scanRegions: (kind) =>
			delay(
				kind === 'cable'
					? [
							{ id: 'full', name: 'Alle Kanäle', transponders: 94 },
							{ id: 'Kabel Deutschland (626/Q256)', name: 'Kabel Deutschland (626/Q256)', transponders: 40 },
							{ id: 'Unitymedia', name: 'Unitymedia', transponders: 38 },
						]
					: [
							{ id: 'full', name: 'Alle Kanäle', transponders: 57 },
							{ id: 'Bayern: DVB-T2', name: 'Bayern: DVB-T2', transponders: 9 },
							{ id: 'Saarland: DVB-T2', name: 'Saarland: DVB-T2', transponders: 6 },
						],
			),
		async startScan() {
			scan = { running: true, progress: 0, tv: 0, radio: 0, found: [] };
			const names = channels.filter((c) => c.source === 'sat').map((c) => c.name);
			window.clearInterval(scanTimer);
			scanTimer = window.setInterval(() => {
				scan = {
					...scan,
					progress: Math.min(100, scan.progress + 4),
					transponder: `${10700 + Math.floor(scan.progress * 20)} MHz H 22000`,
					tv: scan.tv + 3,
					radio: scan.radio + 1,
					found: [...scan.found, names[Math.floor(Math.random() * names.length)]].slice(-8),
				};
				if (scan.progress >= 100) {
					scan.running = false;
					window.clearInterval(scanTimer);
				}
				emit({ type: 'scan', status: scan });
			}, 400);
			return delay(scan);
		},
		scanStatus: () => delay(scan, 30),
		async stopScan() {
			window.clearInterval(scanTimer);
			scan = { ...scan, running: false };
			emit({ type: 'scan', status: scan });
		},

		modules: () => delay(resolveModules(), 60),
		async setModuleEnabled(name, enabled) {
			if (!MODULE_TABLE.some(([n]) => n === name)) throw new ApiError(404, 'no-such-module', name);
			switchedOff = new Set(switchedOff);
			if (enabled) switchedOff.delete(name);
			else switchedOff.add(name);
			pendingRestart.add(name);
			// evod applies it on the next start; the mock shows the result at once
			return delay(resolveModules(), 150);
		},

		caStatus: () => {
			const c = currentState();
			return delay({ channelId: c.channel?.id ?? '', ca: c.ca ?? null });
		},
		softcams: () => delay(softcams),
		async softcam(id, action) {
			softcams = softcams.map((c) => {
				if (action === 'activate') return { ...c, active: c.id === id, running: c.id === id, connected: c.id === id };
				if (c.id !== id) return c;
				if (action === 'stop') return { ...c, running: false, connected: false };
				return { ...c, running: true, connected: true };
			});
			return delay(softcams, 600);
		},
		ciSlots: () => delay(ciSlots),
		async ciAction(slot, action) {
			ciSlots = ciSlots.map((s) =>
				s.slot !== slot ? s : action === 'menu' ? { ...s, mmi: { type: 'menu' as const, title: 'AlphaCrypt', subtitle: 'Hauptmenü', bottom: 'OK: auswählen', items: ['Modul-Info', 'Kartenstatus', 'Jugendschutz-PIN ändern'] } } : { ...s, mmi: undefined },
			);
			emit({ type: 'ci', slots: ciSlots });
			return delay(ciSlots);
		},
		async ciAnswer(slot, choice) {
			ciSlots = ciSlots.map((s) =>
				s.slot !== slot ? s : choice === 3 ? { ...s, mmi: { type: 'enquiry' as const, text: 'Alte PIN eingeben', blind: true, length: 4 } } : { ...s, mmi: undefined },
			);
			emit({ type: 'ci', slots: ciSlots });
			return delay(ciSlots);
		},
		async ciEnquiry(slot) {
			ciSlots = ciSlots.map((s) => (s.slot !== slot ? s : { ...s, mmi: undefined }));
			emit({ type: 'ci', slots: ciSlots });
			return delay(ciSlots);
		},
		ciSettings: () => delay(ciSettings),
		async setCiSettings(s) {
			ciSettings = { ...ciSettings, ...s };
			return delay(ciSettings);
		},

		async meta(q) {
			const key = q.recordingId ?? q.path;
			if (key && pinned.has(key)) return delay(pinned.get(key)!);
			if (!metaSettings.tmdb.enabled && !metaSettings.tvdb.enabled) return delay(null);
			if (!q.title || NO_META.test(q.title)) return delay(null, 300);
			return delay(mockMeta(q.title, q.subtitle), 350 + Math.random() * 300);
		},
		metaSearch: (q) => delay([0, 1, 2, 3].map((v) => mockMeta(q.title, q.subtitle, v)), 500),
		async pinMeta(target, match) {
			const key = target.recordingId ?? target.path ?? '';
			if (!match) {
				pinned.delete(key);
				return delay(null);
			}
			const rec = recordings.find((r) => r.id === target.recordingId);
			const variant = [0, 1, 2, 3].find((v) => mockMeta(rec?.title ?? '', rec?.subtitle, v).id === match.id) ?? 0;
			const m = { ...mockMeta(rec?.title ?? match.id, rec?.subtitle, variant), match: 'pinned' as const };
			pinned.set(key, m);
			return delay(m);
		},
		storage: () => delay(storage),
		async setStorage(dir) {
			storage = { ...storage, dir, parts: storage.parts.map((p) => ({ ...p, path: `${dir || '/var/tuxbox/evo'}/${p.name}` })) };
			return delay(storage, 1200);
		},
		metaSettings: () => delay(metaSettings),
		async setMetaSettings(s) {
			const { tmdb, tvdb, ...rest } = s;
			metaSettings = {
				...metaSettings,
				...rest,
				tmdb: { ...metaSettings.tmdb, ...(tmdb?.enabled !== undefined && { enabled: tmdb.enabled }), ...(tmdb?.apiKey !== undefined && { hasKey: !!tmdb.apiKey, status: undefined }) },
				tvdb: {
					...metaSettings.tvdb,
					...(tvdb?.enabled !== undefined && { enabled: tvdb.enabled }),
					...(tvdb?.apiKey !== undefined && { hasKey: !!tvdb.apiKey, status: undefined }),
					...(tvdb?.pin !== undefined && { hasPin: !!tvdb.pin }),
				},
			};
			return delay(metaSettings, 80);
		},
		async testMeta(p) {
			const cur = metaSettings[p];
			const status = cur.hasKey ? ('ok' as const) : ('invalid-key' as const);
			metaSettings = { ...metaSettings, [p]: { ...cur, status } };
			return delay(metaSettings[p], 700);
		},
		async clearMetaCache() {
			metaSettings = { ...metaSettings, cacheSize: 0 };
			pinned.clear();
			return delay(undefined, 200);
		},

		systemSettings: () => delay(system),
		resolution: () => delay(system),
		async setSystemSettings(s) {
			system = { ...system, ...s };
			return delay(system, 80);
		},
		channelSettings: () => delay(channelSettings),
		async setChannelSettings(s) {
			channelSettings = { ...channelSettings, ...s };
			return delay(channelSettings, 80);
		},
		epgSettings: () => delay(epgSettings),
		async setEpgSettings(s) {
			epgSettings = { ...epgSettings, ...s };
			return delay(epgSettings, 80);
		},
		refreshEpg: () => delay(undefined, 400),
		network: () => delay(network),
		async setNetwork(n) {
			network = { ...n };
			return delay(network, 400);
		},
		phoneRemote: (renew) => delay({ key: renew ? Math.random().toString(16).slice(2).padEnd(32, '0') : '0123456789abcdef0123456789abcdef' }),
		systemInfo: () =>
			delay({
				model: 'AX HD51 4K (Mock)',
				version: 'evo 0.1.0',
				uptime: 3 * 24 * HOUR + 4 * HOUR,
				cpuLoad: 0.23,
				memTotal: 1024e6,
				memFree: 412e6,
				storage: [
					{ path: '/media/hdd', total: 1.0e12, free: 0.62e12 },
					{ path: '/', total: 3.6e9, free: 1.1e9 },
				],
				update: { available: false },
			}),
		weather: () => delay({ location: 'Berlin', temperature: 6, condition: 'cloudy' as const }),
		system: () => delay(undefined, 300),

		subscribe(fn) {
			listeners.add(fn);
			return () => listeners.delete(fn);
		},
	};
}
