/* App-wide state: backend, what is playing, volume, favourites, screens,
 * toasts. Screens read it with useApp(). */
import { createContext, useCallback, useContext, useEffect, useMemo, useRef, useState, type ReactNode } from 'react';
import type { Backend } from '../api/backend';
import { applyTheme, DEFAULT_THEME } from './theme';
import { getLang, setLang, t, type Lang } from './i18n';
import type { AitApp, AitState, CaInfo, Channel, CiSlot, Current, ListMode, Modules, NowNext, PipState, SystemSettings, Weather } from '../api/types';

export type Screen =
	/** list: live TV opens the channel list of that mode (IPTV from Home), at that bouquet */
	| { name: 'tv'; list?: ListMode; bouquet?: string }
	| { name: 'home' }
	| { name: 'guide'; channelId?: string; search?: boolean }
	| { name: 'recordings'; tab?: 'recordings' | 'timers' | 'media' }
	| { name: 'favorites' }
	| { name: 'iptv' }
	| { name: 'settings'; section?: string };

export interface Toast {
	id: number;
	kind: 'info' | 'ok' | 'error';
	text: string;
	/** a later toast with the same key replaces this one */
	key?: string;
}

interface AppState {
	/** the interface's language (system setting); the screens remount when it changes */
	lang: Lang;
	api: Backend;
	current: Current | null;
	nowNext: NowNext | null;
	volume: { volume: number; muted: boolean };
	favorites: Set<string>;
	settings: Pick<SystemSettings, 'infobarSeconds' | 'zapDigitsSeconds'>;
	/** artwork from TMDB/TVDB in programme details (a provider is on and the user wants it) */
	metaInEpg: boolean;
	/** evod's modules; null until the first answer */
	modules: Modules | null;
	/** does a running module offer one of these features (docs/MODULES.md)?
	 *  true while the module list is not known yet */
	has(...features: string[]): boolean;
	screen: Screen;
	/** bumps whenever the infobar should show (zap, OK in TV, info) */
	infobarTick: number;
	volumeTick: number;
	toasts: Toast[];
	/** the box is in standby (system module, event "standby") */
	standby: boolean;
	/** the sleep timer: standby at (Unix s), null = none (system module) */
	sleepAt: number | null;
	/** picture in picture (module pip); null without it */
	pip: PipState | null;
	/** an HbbTV application is open: evo-browser shows it in a view of its
	 *  own above this page, which stays empty meanwhile */
	hbbtv: boolean;
	/** the weather (module weather); null without it or before its first answer */
	weather: Weather | null;

	go(s: Screen): void;
	back(): void;
	toTv(list?: ListMode, bouquet?: string): void;
	zap(ch: Channel | string, bouquet?: string): Promise<void>;
	zapStep(step: number): Promise<void>;
	showInfobar(): void;
	changeVolume(delta: number): void;
	toggleMute(): void;
	toggleFavorite(ch: Channel): Promise<void>;
	/** the box's HDMI input as the picture, or back to live TV */
	toggleHdmiIn(): void;
	/** picture in picture on (the channel, else the live one) or off */
	togglePip(channelId?: string): void;
	/** live TV and picture in picture change channels */
	swapPip(): void;
	/** seconds: how long it stays (else 3.5 s, errors 6 s); key: replaces the toast with that key */
	toast(text: string, kind?: Toast['kind'], opts?: { seconds?: number; key?: string }): void;
	/** one of the live channel's HbbTV applications (only in evo-browser) */
	startHbbtv(app: AitApp): void;
	refreshNowNext(): void;
	setMetaInEpg(on: boolean): void;
	/** after the favourites were saved elsewhere (Favorites screen) */
	syncFavorites(ids: string[]): void;
	/** after the system settings were saved (Settings screen) */
	syncSettings(s: Partial<SystemSettings>): void;
	setModules(m: Modules): void;
}

const Ctx = createContext<AppState | null>(null);

export function useApp(): AppState {
	const c = useContext(Ctx);
	if (!c) throw new Error('useApp outside AppProvider');
	return c;
}

export function AppProvider({ api, children }: { api: Backend; children: ReactNode }) {
	const [current, setCurrent] = useState<Current | null>(null);
	// the CA module's word on the live channel (event "ca"), merged into current
	const [caState, setCaState] = useState<{ channelId: string; ca: CaInfo | null } | null>(null);
	// a CI module that descrambles the live channel (event "ci"): then its
	// word counts, not the softcam's
	const [ciSlots, setCiSlots] = useState<CiSlot[]>([]);
	const cam = ciSlots.find((s) => s.routed && s.routed === current?.channel?.id);
	const camId = cam?.routed;
	// no picture 10 s after the module took the channel: it has no key
	const [camLate, setCamLate] = useState(false);
	const camDark = !!cam && !!current?.video && !current.video.width;
	useEffect(() => {
		setCamLate(false);
		if (!camDark) return;
		const id = setTimeout(() => setCamLate(true), 10000);
		return () => clearTimeout(id);
	}, [camId, camDark]);
	// the ait module's HbbTV applications of the live channel (event "ait")
	const [aitState, setAitState] = useState<AitState | null>(null);
	const currentCa = useMemo<Current | null>(() => {
		if (!current) return current;
		let c = current;
		if (caState && c.channel?.id === caState.channelId) c = { ...c, ca: caState.ca ?? undefined };
		if (cam) c = { ...c, ca: { caids: c.ca?.caids ?? [], via: cam.name || `CI ${cam.slot + 1}`, state: !camDark ? 'descrambling' : camLate ? 'failed' : 'waiting' } };
		if (aitState && c.channel?.id === aitState.channelId) c = { ...c, hbbtv: aitState.apps };
		return c;
	}, [current, caState, aitState, cam, camDark, camLate]);
	const [nowNext, setNowNext] = useState<NowNext | null>(null);
	const [volume, setVolume] = useState({ volume: 50, muted: false });
	const [favorites, setFavorites] = useState<Set<string>>(new Set());
	const [metaInEpg, setMetaInEpg] = useState(false);
	const [modules, setModules] = useState<Modules | null>(null);
	const features = useMemo(() => (modules ? new Set(modules.features) : null), [modules]);
	// without the theme module the default colours; with it (again) its choice
	const hasThemes = features ? features.has('themes') : null;
	useEffect(() => {
		if (hasThemes === false) applyTheme({ theme: DEFAULT_THEME });
		else if (hasThemes) api.themeSettings().then((t) => applyTheme({ theme: t.theme, text: t.text, titles: t.titles }), () => undefined);
	}, [api, hasThemes]);
	const [settings, setSettings] = useState({ infobarSeconds: 5, zapDigitsSeconds: 2 });
	const [lang, setLangState] = useState<Lang>(getLang());
	const takeLang = useCallback((l?: string) => {
		if (setLang(l)) setLangState(getLang());
	}, []);
	// ?screen=home|guide|recordings|favorites|iptv|settings opens that screen
	// at start (development, and browsers that keep MENU for themselves)
	const [stack, setStack] = useState<Screen[]>(() => {
		const name = new URLSearchParams(location.search).get('screen');
		const known = ['home', 'guide', 'recordings', 'favorites', 'iptv', 'settings'];
		return name && known.includes(name) ? [{ name: 'tv' }, { name } as Screen] : [{ name: 'tv' }];
	});
	const [infobarTick, setInfobarTick] = useState(0);
	const [volumeTick, setVolumeTick] = useState(0);
	const [toasts, setToasts] = useState<Toast[]>([]);
	const [standby, setStandby] = useState(false);
	const [sleepAt, setSleepAt] = useState<number | null>(null);
	useEffect(() => {
		api.sleepTimer().then((s) => setSleepAt(s.at), () => undefined);
	}, [api]);
	const [pip, setPip] = useState<PipState | null>(null);
	const [hbbtv, setHbbtv] = useState(false);
	const [weather, setWeather] = useState<Weather | null>(null);
	const pipActive = useRef(false);
	const toastId = useRef(0);
	const zapSeq = useRef(0);

	const toast = useCallback((text: string, kind: Toast['kind'] = 'info', opts: { seconds?: number; key?: string } = {}) => {
		const id = ++toastId.current;
		const { key } = opts;
		setToasts((t) => [...t.filter((x) => !key || x.key !== key).slice(-2), { id, kind, text, key }]);
		const ms = opts.seconds && opts.seconds > 0 ? Math.min(opts.seconds, 600) * 1000 : kind === 'error' ? 6000 : 3500;
		window.setTimeout(() => setToasts((t) => t.filter((x) => x.id !== id)), ms);
	}, []);

	const loadNowNext = useCallback(
		async (chId: string | undefined) => {
			if (!chId) return setNowNext(null);
			try {
				const [nn] = await api.nowNext([chId]);
				setNowNext(nn ?? null);
			} catch {
				setNowNext(null);
			}
		},
		[api],
	);

	// start: what plays, volume, favourites, settings, events
	useEffect(() => {
		api.current().then(
			(c) => {
				setCurrent(c);
				loadNowNext(c.channel?.id);
			},
			(e) => toast(t('Keine Verbindung zum Receiver: {error}', { error: e.message }), 'error'),
		);
		api.volume().then(setVolume, () => undefined);
		api.channels('fav').then((l) => setFavorites(new Set(l.map((c) => c.id))), () => undefined);
		api.systemSettings().then((s) => {
			setSettings({ infobarSeconds: s.infobarSeconds, zapDigitsSeconds: s.zapDigitsSeconds });
			takeLang(s.language);
		}, () => undefined);
		api.modules().then(setModules, () => undefined);
		api.systemInfo().then((i) => setStandby(!!i.standby), () => undefined);
		api.caStatus().then(setCaState, () => undefined); // 404 without ca-softcam
		api.ciSlots().then(setCiSlots, () => undefined); // 404 without ca-ci
		api.ait().then(setAitState, () => undefined); // 404 without ait
		api.pip().then((p) => {
			pipActive.current = p.active;
			setPip(p);
		}, () => undefined); // 404 without pip
		api.metaSettings().then((m) => setMetaInEpg(m.showInEpg && ((m.tmdb.enabled && m.tmdb.hasKey) || (m.tvdb.enabled && m.tvdb.hasKey))), () => undefined);
		return api.subscribe((e) => {
			if (e.type === 'zap') {
				setCurrent(e.current);
				loadNowNext(e.current.channel?.id);
			} else if (e.type === 'modules') setModules({ modules: e.modules, features: e.features });
			else if (e.type === 'volume') setVolume({ volume: e.volume, muted: e.muted });
			else if (e.type === 'video') setCurrent((c) => (c && c.state === 'live' && c.channel?.id === e.channelId ? { ...c, video: e.video } : c));
			else if (e.type === 'ca') setCaState({ channelId: e.channelId, ca: e.ca });
			else if (e.type === 'ci') setCiSlots(e.slots);
			// after each update of the module (at start its first answer comes late)
			else if (e.type === 'message') toast(e.text, 'info', { seconds: e.seconds, key: e.key });
			else if (e.type === 'cec') cecVolume.current = e.enabled ? e.volume : 'box';
			else if (e.type === 'weather') setWeather({ location: e.location, temperature: e.temperature, condition: e.condition });
			else if (e.type === 'theme') applyTheme({ theme: e.theme, text: e.text, titles: e.titles });
			else if (e.type === 'ait') {
				const { type: _t, ...state } = e;
				setAitState(state);
			}
			else if (e.type === 'pip') {
				const { type: _t, error, failed, ...state } = e;
				if (error) toast(failed ? t('Bild im Bild ({failed}): {error}', { failed, error }) : t('Bild im Bild: {error}', { error }), 'error');
				// it ended without being asked to: say why
				else if (pipActive.current && !state.active && state.problem === 'tuner-taken')
					toast(t('Bild im Bild beendet: der Tuner wird für Live-TV oder eine Aufnahme gebraucht'));
				pipActive.current = state.active;
				setPip(state);
			}
			// the box plays the channel again after a playback (event zap)
			else if (e.type === 'playback' && !e.active && e.reason === 'ended') toast(e.title ? t('{title} ist zu Ende', { title: e.title }) : t('Wiedergabe ist zu Ende'));
			else if (e.type === 'sleep') {
				setSleepAt(e.at);
				if (e.warn) toast(t('Sleeptimer: Standby in einer Minute'));
			} else if (e.type === 'standby') {
				setStandby(e.on);
				// standby lands in live TV; waking up shows the infobar there
				if (e.on) setStack([{ name: 'tv' }]);
				else setInfobarTick((t) => t + 1);
			}
			else if (e.type === 'epg') {
				setCurrent((c) => {
					if (c?.channel && e.channelIds.includes(c.channel.id)) loadNowNext(c.channel.id);
					return c;
				});
			}
		});
	}, [api, loadNowNext, toast]);

	// HDMI-CEC: where the volume keys go (module cec; 'box' without it)
	const hasCec = !!modules && modules.features.includes('cec');
	const cecVolume = useRef<'box' | 'tv' | 'amp'>('box');
	useEffect(() => {
		cecVolume.current = 'box';
		if (hasCec) api.cecSettings().then((c) => (cecVolume.current = c.enabled ? c.volume : 'box'), () => undefined);
	}, [api, hasCec]);

	// the weather once the module runs (Home, the infobar)
	const hasWeather = !modules || modules.features.includes('weather');
	useEffect(() => {
		if (hasWeather) api.weather().then(setWeather, () => setWeather(null));
		else setWeather(null);
	}, [api, hasWeather]);

	// now/next rolls over when the programme ends
	useEffect(() => {
		const end = nowNext?.now ? nowNext.now.start + nowNext.now.duration : 0;
		if (!end || !current?.channel) return;
		const wait = Math.max(1000, end * 1000 - Date.now() + 1500);
		const t = window.setTimeout(() => loadNowNext(current.channel!.id), Math.min(wait, 2 ** 31 - 1));
		return () => window.clearTimeout(t);
	}, [nowNext, current, loadNowNext]);

	const zap = useCallback(
		async (ch: Channel | string, bouquet?: string) => {
			const id = typeof ch === 'string' ? ch : ch.id;
			const seq = ++zapSeq.current;
			if (typeof ch !== 'string') setCurrent((c) => ({ ...(c ?? { state: 'live' }), channel: ch, problem: undefined }) as Current);
			setInfobarTick((t) => t + 1);
			try {
				const c = await api.zap(id, bouquet);
				if (seq !== zapSeq.current) return;
				setCurrent(c);
				loadNowNext(c.channel?.id);
			} catch (e: any) {
				toast(t('Umschalten fehlgeschlagen: {error}', { error: e.message }), 'error');
			}
		},
		[api, loadNowNext, toast],
	);

	const zapStep = useCallback(
		async (step: number) => {
			const seq = ++zapSeq.current;
			setInfobarTick((t) => t + 1);
			try {
				const c = await api.zapRelative(step);
				if (seq !== zapSeq.current) return;
				setCurrent(c);
				loadNowNext(c.channel?.id);
			} catch (e: any) {
				toast(t('Umschalten fehlgeschlagen: {error}', { error: e.message }), 'error');
			}
		},
		[api, loadNowNext, toast],
	);

	const changeVolume = useCallback(
		(delta: number) => {
			// the television or AV receiver shows its own volume
			if (cecVolume.current !== 'box') return void api.cecVolume(delta > 0 ? 'up' : 'down').catch(() => undefined);
			setVolumeTick((t) => t + 1);
			setVolume((v) => {
				const nv = { volume: Math.max(0, Math.min(100, v.volume + delta)), muted: false };
				api.setVolume(nv).catch(() => undefined);
				return nv;
			});
		},
		[api],
	);

	const toggleMute = useCallback(() => {
		if (cecVolume.current !== 'box') return void api.cecVolume('mute').catch(() => undefined);
		setVolumeTick((t) => t + 1);
		setVolume((v) => {
			const nv = { ...v, muted: !v.muted };
			api.setVolume({ muted: nv.muted }).catch(() => undefined);
			return nv;
		});
	}, [api]);

	const toggleFavorite = useCallback(
		async (ch: Channel) => {
			const next = new Set(favorites);
			const had = next.has(ch.id);
			if (had) next.delete(ch.id);
			else next.add(ch.id);
			setFavorites(next);
			try {
				const order = await api.channels('fav').then((l) => l.map((c) => c.id));
				const ids = had ? order.filter((x) => x !== ch.id) : [...order.filter((x) => x !== ch.id), ch.id];
				await api.setFavorites(ids);
				toast(had ? t('{name} aus den Favoriten entfernt', { name: ch.name }) : t('{name} zu den Favoriten hinzugefügt', { name: ch.name }), 'ok');
			} catch (e: any) {
				setFavorites(favorites);
				toast(t('Favoriten nicht gespeichert: {error}', { error: e.message }), 'error');
			}
		},
		[api, favorites, toast],
	);

	const hdmiIn = !!current?.playback?.active && current.playback.kind === 'hdmi';
	const toggleHdmiIn = useCallback(() => {
		setStack([{ name: 'tv' }]);
		(hdmiIn ? api.stopPlayback() : api.playHdmiIn()).catch((e) => toast(e.message, 'error'));
	}, [api, hdmiIn, toast]);

	const togglePip = useCallback(
		(channelId?: string) => {
			// another channel while it runs: that one in the window
			const off = pip?.active && (!channelId || channelId === pip.channel?.id);
			(off ? api.stopPip() : api.startPip(channelId)).then(setPip, (e) => toast(e.message, 'error'));
		},
		[api, pip, toast],
	);

	const swapPip = useCallback(() => {
		if (!pip?.active) return toast(t('Bild im Bild ist aus'));
		api.swapPip().catch((e) => toast(e.message, 'error'));
	}, [api, pip, toast]);

	// HbbTV: evo-browser opens the application in a view of its own above
	// this page ("evoHbbtv", browser/main.c) and says 'evo-hbbtv' {active:
	// false} once it is closed (MENU, the application's window.close()); what
	// it played ends then, the live picture is whole again
	useEffect(() => {
		const onHbbtv = (e: Event) => {
			if ((e as CustomEvent<{ active: boolean }>).detail?.active) return;
			setHbbtv(false);
			api.hbbtvStop().catch(() => undefined);
		};
		window.addEventListener('evo-hbbtv', onHbbtv);
		return () => window.removeEventListener('evo-hbbtv', onHbbtv);
	}, [api]);

	const startHbbtv = useCallback(
		(app: AitApp) => {
			const handler = (window as unknown as { webkit?: { messageHandlers?: { evoHbbtv?: { postMessage(m: unknown): void } } } }).webkit?.messageHandlers?.evoHbbtv;
			if (!handler) return toast(t('HbbTV gibt es nur im Browser des Receivers'));
			// DVB channels: <source>-<onid>-<tsid>-<sid>, hexadecimal
			const ids = /-([0-9a-f]+)-([0-9a-f]+)-([0-9a-f]+)$/.exec(current?.channel?.id ?? '');
			const [onid, tsid, sid] = ids ? ids.slice(1).map((x) => parseInt(x, 16)) : [-1, -1, -1];
			setHbbtv(true);
			// the start application shows itself on red only: evo-browser
			// hands it that key once it has loaded
			// (apps: they refer to each other as dvb://current.ait/<org>.<app>)
			const apps = (current?.hbbtv ?? [app]).map((a) => `${parseInt(a.orgId, 16).toString(16)}.${a.appId.toString(16)}=${a.url}`);
			handler.postMessage({ action: 'open', url: app.url, apps, onid, tsid, sid, channel: current?.channel?.name ?? '', lang: lang === 'en' ? 'ENG' : 'DEU', red: app.control === 'autostart' });
		},
		[current?.channel?.id, current?.channel?.name, current?.hbbtv, lang, toast],
	);

	const value = useMemo<AppState>(
		() => ({
			api,
			current: currentCa,
			nowNext,
			volume,
			favorites,
			settings,
			metaInEpg: metaInEpg && (!features || features.has('tmdb') || features.has('tvdb')),
			modules,
			has: (...f) => !features || f.some((x) => features.has(x)),
			screen: stack[stack.length - 1],
			infobarTick,
			volumeTick,
			toasts,
			standby,
			sleepAt,
			pip,
			hbbtv,
			startHbbtv,
			weather,
			go: (s) => setStack((st) => (st[st.length - 1].name === s.name ? [...st.slice(0, -1), s] : [...st, s])),
			back: () => setStack((st) => (st.length > 1 ? st.slice(0, -1) : st)),
			toTv: (list?: ListMode, bouquet?: string) => setStack([{ name: 'tv', list, bouquet }]),
			zap,
			zapStep,
			showInfobar: () => setInfobarTick((t) => t + 1),
			changeVolume,
			toggleMute,
			toggleFavorite,
			toggleHdmiIn,
			togglePip,
			swapPip,
			toast,
			refreshNowNext: () => loadNowNext(current?.channel?.id),
			setMetaInEpg,
			syncFavorites: (ids) => setFavorites(new Set(ids)),
			setModules,
			syncSettings: (p) => {
				setSettings((o) => ({
					infobarSeconds: p.infobarSeconds ?? o.infobarSeconds,
					zapDigitsSeconds: p.zapDigitsSeconds ?? o.zapDigitsSeconds,
				}));
				if (p.language) takeLang(p.language);
			},
			lang,
		}),
		[api, lang, takeLang, currentCa, nowNext, volume, favorites, settings, metaInEpg, modules, features, stack, infobarTick, volumeTick, toasts, standby, sleepAt, zap, zapStep, changeVolume, toggleMute, toggleFavorite, toggleHdmiIn, togglePip, swapPip, pip, hbbtv, startHbbtv, weather, toast, loadNowNext],
	);

	return <Ctx.Provider value={value}>{children}</Ctx.Provider>;
}
