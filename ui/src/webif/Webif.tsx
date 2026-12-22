/* The web interface (webif/main.tsx): remote and screen, channels with
 * EPG (zap, record), timers, recordings, the box. Mouse and keyboard,
 * no focus navigation of the TV interface. */
import { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import {
	ChevronDown,
	ChevronLeft,
	ChevronRight,
	ChevronUp,
	Circle,
	FastForward,
	Play,
	Power,
	Rewind,
	Square,
	VolumeX,
	type LucideIcon,
} from 'lucide-react';
import { ApiError, type Backend } from '../api/backend';
import type { Channel, Current, EpgEvent, NowNext, Recording, SystemInfo, Timer, Tuner } from '../api/types';
import { bytes, dayLabel, hhmm, minutes, progress, shortDate } from '../lib/format';
import { setLang, t } from '../lib/i18n';
import { ApiHelp } from './ApiHelp';
import { GuidePane } from './Guide';
import { SettingsPane } from './Settings';
import { BouquetSelect, useBouquets } from './picker';

type Tab = 'remote' | 'channels' | 'guide' | 'timers' | 'recordings' | 'box' | 'settings' | 'api';
const TABS: { id: Tab; label: string }[] = [
	{ id: 'remote', label: 'Fernbedienung' },
	{ id: 'channels', label: 'Sender' },
	{ id: 'guide', label: 'Programm' },
	{ id: 'timers', label: 'Timer' },
	{ id: 'recordings', label: 'Aufnahmen' },
	{ id: 'box', label: 'Box' },
	{ id: 'settings', label: 'Einstellungen' },
	{ id: 'api', label: 'API' },
];

interface Props {
	api: Backend;
	/** the box's address ('' = the one that served the page) */
	base: string;
}

function errText(e: unknown): string {
	return e instanceof Error ? e.message : String(e);
}

/* the calls of this page that the Backend interface has not: module webif,
 * the login (port 80, core/http.cpp) and the API tokens */
async function call<T = unknown>(base: string, method: string, path: string, body?: unknown): Promise<T> {
	const r = await fetch(base + path, {
		method,
		headers: body !== undefined ? { 'Content-Type': 'application/json' } : undefined,
		body: body !== undefined ? JSON.stringify(body) : undefined,
	});
	const text = await r.text();
	let d: any = undefined;
	try {
		d = text ? JSON.parse(text) : undefined;
	} catch {
		/* not JSON */
	}
	if (!r.ok) throw new ApiError(r.status, d?.error ?? 'error', d?.message ?? r.statusText);
	return d as T;
}

/** writing on port 80 without the login */
const needsLogin = (e: unknown) => e instanceof ApiError && e.status === 401 && e.code === 'login';

const tabOfHash = (): Tab => TABS.find((x) => location.hash.split('/')[0] === '#' + x.id)?.id ?? 'remote';

export function Webif({ api, base }: Props) {
	const [tab, setTab] = useState<Tab>(tabOfHash);
	// an address typed or a bookmark opened in the same tab
	useEffect(() => {
		const onHash = () => setTab(tabOfHash());
		window.addEventListener('hashchange', onHash);
		return () => window.removeEventListener('hashchange', onHash);
	}, []);
	const [, setLangTick] = useState(0);
	const [note, setNote] = useState<{ text: string; error?: boolean } | null>(null);
	const [current, setCurrent] = useState<Current | null>(null);
	// the login: undefined while asked, null = not logged in
	const [user, setUser] = useState<string | null | undefined>(undefined);
	const [loginOpen, setLoginOpen] = useState(false);
	// the phone key of the TV's QR code: the remote's keys without the login
	const [phone, setPhone] = useState(false);
	const noteTimer = useRef(0);

	const notify = useCallback((text: string, error = false) => {
		setNote({ text, error });
		clearTimeout(noteTimer.current);
		noteTimer.current = window.setTimeout(() => setNote(null), 4000);
	}, []);
	const fail = useCallback(
		(e: unknown) => {
			if (needsLogin(e)) {
				setUser(null);
				setLoginOpen(true);
				notify(t('Zum Ändern bitte anmelden'), true);
			} else notify(errText(e), true);
		},
		[notify],
	);

	useEffect(() => {
		call<{ user: string | null; phone?: boolean }>(base, 'GET', '/api/login')
			.then((w) => {
				setUser(w.user);
				setPhone(!!w.phone);
			})
			// 8090 (development): no login there
			.catch(() => setUser(null));
	}, [base]);
	const logout = () =>
		call(base, 'POST', '/api/logout', {})
			.then(() => {
				setUser(null);
				notify(t('Abgemeldet'));
			})
			.catch(fail);

	// the box's language
	useEffect(() => {
		api.systemSettings()
			.then((s) => setLang(s.language) && setLangTick((n) => n + 1))
			.catch(() => {});
	}, [api]);

	// what plays, kept up by the server events
	const refreshCurrent = useCallback(() => api.current().then(setCurrent).catch(() => {}), [api]);
	useEffect(() => {
		refreshCurrent();
		const off = api.subscribe((e) => {
			if (e.type === 'zap') setCurrent(e.current);
			else if (e.type === 'playback' || e.type === 'standby') refreshCurrent();
		});
		const iv = window.setInterval(refreshCurrent, 30000);
		return () => {
			off();
			clearInterval(iv);
		};
	}, [api, refreshCurrent]);

	const go = (id: Tab) => {
		setTab(id);
		history.replaceState(null, '', '#' + id);
	};

	return (
		<div className="wi">
			<header className="wi-head">
				<div className="wi-brand">
					e<span>V</span>o
				</div>
				<nav className="wi-tabs">
					{TABS.map((x) => (
						<button key={x.id} className={x.id === tab ? 'on' : ''} onClick={() => go(x.id)}>
							{t(x.label)}
						</button>
					))}
				</nav>
				<div className="wi-user">
					{user ? (
						<>
							<span className="dim">{user}</span>
							<button className="small" onClick={logout}>
								{t('Abmelden')}
							</button>
						</>
					) : user === null ? (
						<>
							{phone && <span className="dim">{t('Handy-Fernbedienung')}</span>}
							<button className="small" onClick={() => setLoginOpen(true)}>
								{t('Anmelden')}
							</button>
						</>
					) : null}
				</div>
				<div className="wi-now">
					{current?.channel ? (
						<>
							<b>{current.channel.name}</b>
							{current.state !== 'live' && current.playback?.title && current.playback.title !== current.channel.name ? <span> · {current.playback.title}</span> : null}
						</>
					) : (
						<span className="dim">{t('Kein Sender')}</span>
					)}
				</div>
			</header>
			<main className="wi-main">
				{tab === 'remote' && <RemotePane api={api} base={base} fail={fail} />}
				{tab === 'channels' && <ChannelsPane api={api} current={current} notify={notify} fail={fail} onZap={setCurrent} />}
				{tab === 'guide' && <GuidePane api={api} current={current} notify={notify} fail={fail} onZap={setCurrent} />}
				{tab === 'timers' && <TimersPane api={api} notify={notify} fail={fail} />}
				{tab === 'recordings' && <RecordingsPane api={api} notify={notify} fail={fail} />}
				{tab === 'box' && <BoxPane api={api} base={base} current={current} user={user ?? null} notify={notify} fail={fail} />}
				{tab === 'settings' && <SettingsPane api={api} notify={notify} fail={fail} />}
				{tab === 'api' && <ApiHelp base={base} />}
			</main>
			{loginOpen && (
				<LoginDialog
					base={base}
					onClose={() => setLoginOpen(false)}
					onLogin={(u) => {
						setUser(u);
						setLoginOpen(false);
						notify(t('Angemeldet als {user}', { user: u }));
					}}
				/>
			)}
			{note && <div className={'wi-note' + (note.error ? ' err' : '')}>{note.text}</div>}
		</div>
	);
}

/* ------------------------------------------------------------ remote */

const sendKey = (base: string, code: number, hold = 0) => call(base, 'POST', '/api/webif/key', { code, hold });

// linux/input-event-codes.h, as nav/remote.ts maps them
// icons, not characters: ⏻ and the media symbols are missing in many fonts
type K = { label: string; code: number; cls?: string; title?: string; icon?: LucideIcon };
// laid out as the AX HD51 remote (neutrino's yWeb image rc_ax_hd51.png);
// its keys evo has no use for are gaps (code 0). LIST is KEY_FAVORITES: Fav.
const GAP: K = { label: '', code: 0 };
const ROWS: K[][] = [
	[{ label: 'Power', icon: Power, code: 116, cls: 'power round', title: 'Standby' }, GAP, GAP, { label: 'Mute', icon: VolumeX, code: 113, cls: 'mute round', title: 'Ton aus' }],
	[{ label: 'Sleep', code: 142, title: 'Sleeptimer' }, { label: 'TV', code: 377 }, { label: 'Radio', code: 385 }, { label: '?', code: 138, title: 'Hilfe' }],
	[{ label: '1', code: 2 }, { label: '2', code: 3 }, { label: '3', code: 4 }],
	[{ label: '4', code: 5 }, { label: '5', code: 6 }, { label: '6', code: 7 }],
	[{ label: '7', code: 8 }, { label: '8', code: 9 }, { label: '9', code: 10 }],
	[GAP, { label: '0', code: 11 }, GAP],
	[
		{ label: '', code: 398, cls: 'red' },
		{ label: '', code: 399, cls: 'green' },
		{ label: '', code: 400, cls: 'yellow' },
		{ label: '', code: 401, cls: 'blue' },
	],
	[{ label: 'Menü', code: 139 }, { label: 'Up', icon: ChevronUp, code: 103 }, { label: 'Info', code: 358 }],
	[{ label: 'Left', icon: ChevronLeft, code: 105 }, { label: 'OK', code: 352, cls: 'ok' }, { label: 'Right', icon: ChevronRight, code: 106 }],
	[{ label: 'Exit', code: 174, title: 'Halten: zurück zum TV' }, { label: 'Down', icon: ChevronDown, code: 108 }, { label: 'EPG', code: 365 }],
	[{ label: 'Vol +', code: 115 }, GAP, { label: 'CH +', code: 402 }],
	[{ label: 'Vol −', code: 114 }, { label: 'Fav', code: 364 }, { label: 'CH −', code: 403 }],
	[GAP, { label: 'Record', icon: Circle, code: 167, cls: 'rec' }, GAP],
	[{ label: 'Rewind', icon: Rewind, code: 168 }, GAP, { label: 'Forward', icon: FastForward, code: 208 }],
	[{ label: 'Stop', icon: Square, code: 128 }, GAP, { label: 'Play/Pause', icon: Play, code: 164 }],
];

// the PC keyboard
const KEYBOARD: Record<string, number> = {
	ArrowUp: 103,
	ArrowDown: 108,
	ArrowLeft: 105,
	ArrowRight: 106,
	Enter: 352,
	Backspace: 174,
	Escape: 174,
	m: 139,
	i: 358,
	e: 365,
	'+': 115,
	'-': 114,
	PageUp: 402,
	PageDown: 403,
	F1: 398,
	F2: 399,
	F3: 400,
	F4: 401,
	' ': 164,
};
for (let d = 1; d <= 9; d++) KEYBOARD[String(d)] = d + 1;
KEYBOARD['0'] = 11;

const HOLD_MS = 700;

function RemotePane({ api, base, fail }: { api: Backend; base: string; fail: (e: unknown) => void }) {
	const [shot, setShot] = useState(0);
	const [auto, setAuto] = useState(false);
	const [loading, setLoading] = useState(false);
	const later = useRef(0);

	const refresh = useCallback(() => {
		setLoading(true);
		setShot(Date.now());
	}, []);
	// no screenshot on entering: the logo until a key of the remote or Aktualisieren
	useEffect(() => {
		if (!auto) return;
		const iv = window.setInterval(refresh, 3000);
		return () => clearInterval(iv);
	}, [auto, refresh]);

	const press = useCallback(
		(code: number, hold = 0) => {
			sendKey(base, code, hold)
				.then(() => {
					// the screen after the interface painted
					clearTimeout(later.current);
					later.current = window.setTimeout(refresh, 700);
				})
				.catch(fail);
		},
		[base, fail, refresh],
	);

	// the PC keyboard, outside text fields
	useEffect(() => {
		const onKey = (e: KeyboardEvent) => {
			if (e.ctrlKey || e.altKey || e.metaKey) return;
			const tag = (e.target as HTMLElement).tagName;
			if (tag === 'INPUT' || tag === 'TEXTAREA' || tag === 'SELECT') return;
			const code = KEYBOARD[e.key];
			if (code === undefined) return;
			e.preventDefault();
			press(code);
		};
		window.addEventListener('keydown', onKey);
		return () => window.removeEventListener('keydown', onKey);
	}, [press]);

	void api;
	return (
		<div className="wi-remote">
			<section className="wi-screen">
				<div className={'wi-screen__img' + (shot ? '' : ' idle')}>
					{!shot && (
						<div className="wi-screen__logo">
							e<span>V</span>o
						</div>
					)}
					{shot > 0 && (
						<img
							src={`${base}/api/webif/screenshot?ts=${shot}`}
							alt={t('Bildschirm')}
							onLoad={() => setLoading(false)}
							onError={() => setLoading(false)}
						/>
					)}
					{loading && <div className="wi-spin" />}
				</div>
				<div className="wi-row">
					<button onClick={refresh}>{t('Aktualisieren')}</button>
					<label className="wi-check">
						<input type="checkbox" checked={auto} onChange={(e) => setAuto(e.target.checked)} /> {t('Automatisch (3 s)')}
					</label>
					{shot > 0 && (
						<a className="wi-link" href={`${base}/api/webif/screenshot?ts=${shot}`} download="evo.png">
							{t('Speichern')}
						</a>
					)}
				</div>
				<p className="dim small">{t('Tastatur: Pfeile, Enter, Backspace, 0–9, M Menü, I Info, E EPG, F1–F4 Farbtasten, +/− Lautstärke')}</p>
			</section>
			<RemoteKeys press={press} />
		</div>
	);
}

/** the remote's keys (ROWS); a key held HOLD_MS or longer is sent with its time */
function RemoteKeys({ press }: { press: (code: number, hold?: number) => void }) {
	const down = useRef<{ code: number; at: number } | null>(null);
	return (
		<section className="wi-rc">
			{ROWS.map((row, i) => (
				<div key={i} className={'wi-rc__row n' + row.length + (row[0].cls === 'red' ? ' colors' : '')}>
					{row.map((k, j) =>
						k.code === 0 ? (
							<span key={'gap' + j} />
						) : (
							<button
								key={k.code + '-' + j}
								className={'wi-key ' + (k.cls ?? '')}
								title={k.title ? t(k.title) : undefined}
								onPointerDown={() => (down.current = { code: k.code, at: Date.now() })}
								onPointerLeave={() => (down.current = null)}
								onPointerUp={() => {
									const d = down.current;
									down.current = null;
									if (!d || d.code !== k.code) return;
									const held = Date.now() - d.at;
									press(k.code, held >= HOLD_MS ? held : 0);
								}}
							>
								{k.icon ? <k.icon size={18} strokeWidth={2.2} aria-label={k.label} /> : k.label === 'Menü' ? t('Menü') : k.label}
							</button>
						),
					)}
				</div>
			))}
		</section>
	);
}

/** the phone's page (#phone, where the TV's QR code leads): the remote alone,
 *  over the whole screen, the channel above it */
export function PhoneRemote({ api, base }: { api: Backend; base: string }) {
	const [current, setCurrent] = useState<Current | null>(null);
	const [note, setNote] = useState<string | null>(null);
	const timer = useRef(0);
	useEffect(() => {
		const refresh = () => api.current().then(setCurrent).catch(() => {});
		refresh();
		const off = api.subscribe((e) => {
			if (e.type === 'zap') setCurrent(e.current);
			else if (e.type === 'playback' || e.type === 'standby') refresh();
		});
		return off;
	}, [api]);
	const press = useCallback(
		(code: number, hold = 0) => {
			navigator.vibrate?.(12);
			sendKey(base, code, hold).catch((e) => {
				setNote(needsLogin(e) ? t('Der Code gilt nicht mehr: den QR-Code am Fernseher neu scannen') : errText(e));
				clearTimeout(timer.current);
				timer.current = window.setTimeout(() => setNote(null), 5000);
			});
		},
		[base],
	);
	return (
		<div className="wi-phone">
			<header className="wi-phone__head">
				<span className="wi-brand">
					e<span>V</span>o
				</span>
				<span className="wi-phone__now">{current?.channel ? current.channel.name : t('Kein Sender')}</span>
			</header>
			<RemoteKeys press={press} />
			<a className="wi-phone__full" href="#remote">
				{t('Ganze Weboberfläche')}
			</a>
			{note && <div className="wi-note err">{note}</div>}
		</div>
	);
}

/* ---------------------------------------------------------- channels */

function ChannelsPane({
	api,
	current,
	notify,
	fail,
	onZap,
}: {
	api: Backend;
	current: Current | null;
	notify: (s: string, error?: boolean) => void;
	fail: (e: unknown) => void;
	onZap: (c: Current) => void;
}) {
	// the list the TV zapped from, else one with the channel
	const list = useBouquets(api, fail, current?.channel ?? null, current?.bouquet);
	const { bouquet } = list;
	const [channels, setChannels] = useState<Channel[]>([]);
	const [now, setNow] = useState<Record<string, NowNext>>({});
	const [filter, setFilter] = useState('');
	const [sel, setSel] = useState<Channel | null>(null);
	const [events, setEvents] = useState<EpgEvent[] | null>(null);
	const [timers, setTimers] = useState<Timer[]>([]);

	useEffect(() => {
		if (!bouquet) return setChannels([]);
		let gone = false;
		api.channels(bouquet)
			.then(async (ch) => {
				if (gone) return;
				setChannels(ch);
				// now/next in batches (the query carries the ids)
				const map: Record<string, NowNext> = {};
				for (let i = 0; i < ch.length && i < 600 && !gone; i += 100) {
					const nn = await api.nowNext(ch.slice(i, i + 100).map((c) => c.id)).catch(() => []);
					for (const n of nn) map[n.channelId] = n;
					if (!gone) setNow({ ...map });
				}
			})
			.catch(fail);
		return () => {
			gone = true;
		};
	}, [api, bouquet, fail]);

	const loadTimers = useCallback(() => api.timers().then(setTimers).catch(() => {}), [api]);
	useEffect(() => {
		loadTimers();
	}, [loadTimers]);

	useEffect(() => {
		if (!sel) return setEvents(null);
		setEvents(null);
		const from = Math.floor(Date.now() / 1000) - 3 * 3600;
		api.events(sel.id, from, from + 4 * 86400)
			.then((ev) => setEvents(ev.filter((e) => e.start + e.duration > Date.now() / 1000)))
			.catch((e) => {
				setEvents([]);
				fail(e);
			});
	}, [api, sel, fail]);

	const zap = (c: Channel) =>
		api.zap(c.id)
			.then((cur) => {
				onZap(cur);
				// scrambled: the softcam or the CI module only begins now
				if (cur.problem && cur.problem !== 'scrambled') notify(t('{name}: {problem}', { name: c.name, problem: cur.message ?? t(PROBLEM[cur.problem]) }), true);
				else notify(t('Umgeschaltet auf {name}', { name: c.name }));
			})
			.catch(fail);

	const record = (ev: EpgEvent) => {
		if (!sel) return;
		api.addTimer({ type: 'record', channelId: sel.id, eventId: ev.id, start: ev.start, end: ev.start + ev.duration, title: ev.title, repeat: 'once' })
			.then(() => {
				notify(t('Aufnahme geplant: {title}', { title: ev.title }));
				loadTimers();
			})
			.catch(fail);
	};

	const shown = useMemo(() => {
		const f = filter.trim().toLowerCase();
		return f ? channels.filter((c) => c.name.toLowerCase().includes(f)) : channels;
	}, [channels, filter]);
	const planned = useMemo(() => new Set(timers.filter((x) => x.eventId).map((x) => x.eventId)), [timers]);

	return (
		<div className="wi-channels">
			<section className="wi-list">
				<div className="wi-row">
					<BouquetSelect list={list} />
				</div>
				<input className="wi-input" placeholder={t('Sender suchen')} value={filter} onChange={(e) => setFilter(e.target.value)} />
				<ul className="wi-chlist">
					{shown.map((c) => {
						const n = now[c.id]?.now;
						const live = current?.channel?.id === c.id;
						return (
							<li key={c.id} className={(sel?.id === c.id ? 'sel ' : '') + (live ? 'live' : '')} onClick={() => setSel(c)}>
								<span className="num">{c.number}</span>
								<span className="body">
									<span className="name">{c.name}</span>
									{n && (
										<span className="ev">
											{hhmm(n.start)} {n.title}
											<i className="bar">
												<i style={{ width: `${Math.round(progress(n.start, n.duration) * 100)}%` }} />
											</i>
										</span>
									)}
								</span>
								<button
									className="small"
									onClick={(e) => {
										e.stopPropagation();
										zap(c);
									}}
								>
									{t('Umschalten')}
								</button>
							</li>
						);
					})}
				</ul>
			</section>
			<section className="wi-epg">
				{!sel ? (
					<p className="dim">{t('Sender wählen, um sein Programm zu sehen')}</p>
				) : (
					<>
						<div className="wi-row">
							<h2 className="grow">{sel.name}</h2>
							<button onClick={() => zap(sel)}>{t('Umschalten')}</button>
						</div>
						{events === null ? (
							<div className="wi-spin static" />
						) : events.length === 0 ? (
							<p className="dim">{t('Keine Programmdaten')}</p>
						) : (
							<ul className="wi-events">
								{events.map((ev, i) => (
									<li key={ev.id}>
										{(i === 0 || dayLabel(ev.start) !== dayLabel(events[i - 1].start)) && <h3>{dayLabel(ev.start)}</h3>}
										<div className="wi-event">
											<span className="time">
												{hhmm(ev.start)}–{hhmm(ev.start + ev.duration)}
											</span>
											<details className="grow">
												<summary>
													<b>{ev.title}</b>
													{ev.subtitle && <span className="dim"> · {ev.subtitle}</span>}
												</summary>
												{ev.description && <p>{ev.description}</p>}
												<p className="dim small">{minutes(ev.duration)}{ev.genre ? ' · ' + ev.genre : ''}</p>
											</details>
											{planned.has(ev.id) ? (
												<span className="tag rec">{t('geplant')}</span>
											) : (
												<button className="small rec" onClick={() => record(ev)}>
													⏺ {t('Aufnehmen')}
												</button>
											)}
										</div>
									</li>
								))}
							</ul>
						)}
					</>
				)}
			</section>
		</div>
	);
}

export const PROBLEM: Record<NonNullable<Current['problem']>, string> = {
	// as LiveTV.tsx
	'no-signal': 'Kein Signal',
	scrambled: 'Sender verschlüsselt',
	'stream-error': 'Sender nicht auf Sendung',
	'no-tuner': 'Kein freier Tuner',
};

/* ------------------------------------------------- timers, recordings */

const REPEAT: Record<Timer['repeat'], string> = { once: 'einmal', daily: 'täglich', weekdays: 'werktags', weekly: 'wöchentlich' };
const STATE: Record<Timer['state'], string> = { scheduled: 'geplant', running: 'läuft', done: 'fertig', failed: 'fehlgeschlagen' };

function TimersPane({ api, notify, fail }: { api: Backend; notify: (s: string) => void; fail: (e: unknown) => void }) {
	const [timers, setTimers] = useState<Timer[] | null>(null);
	const load = useCallback(() => api.timers().then((x) => setTimers(x.sort((a, b) => a.start - b.start))).catch(fail), [api, fail]);
	useEffect(() => {
		load();
	}, [load]);
	const remove = (x: Timer) => {
		if (!confirm(t('Timer „{title}“ löschen?', { title: x.title }))) return;
		api.deleteTimer(x.id)
			.then(() => {
				notify(t('Timer gelöscht'));
				load();
			})
			.catch(fail);
	};
	if (!timers) return <div className="wi-spin static" />;
	if (!timers.length) return <p className="dim">{t('Keine Timer')}</p>;
	return (
		<table className="wi-table">
			<thead>
				<tr>
					<th>{t('Wann')}</th>
					<th>{t('Sendung')}</th>
					<th>{t('Sender')}</th>
					<th>{t('Art')}</th>
					<th>{t('Status')}</th>
					<th />
				</tr>
			</thead>
			<tbody>
				{timers.map((x) => (
					<tr key={x.id} className={x.state}>
						<td className="nowrap">
							{shortDate(x.start)} {hhmm(x.start)}–{hhmm(x.end)}
						</td>
						<td>{x.title}</td>
						<td>{x.channelName}</td>
						<td>
							{x.type === 'record' ? t('Aufnahme') : t('Umschalten')} · {t(REPEAT[x.repeat])}
						</td>
						<td>{t(STATE[x.state])}</td>
						<td>
							<button className="small" onClick={() => remove(x)}>
								{t('Löschen')}
							</button>
						</td>
					</tr>
				))}
			</tbody>
		</table>
	);
}

function RecordingsPane({ api, notify, fail }: { api: Backend; notify: (s: string) => void; fail: (e: unknown) => void }) {
	const [recs, setRecs] = useState<Recording[] | null>(null);
	const load = useCallback(() => api.recordings().then((x) => setRecs(x.sort((a, b) => b.start - a.start))).catch(fail), [api, fail]);
	useEffect(() => {
		load();
	}, [load]);
	const remove = (r: Recording) => {
		if (!confirm(t('Aufnahme „{title}“ löschen?', { title: r.title }))) return;
		api.deleteRecording(r.id)
			.then(() => {
				notify(t('Aufnahme gelöscht'));
				load();
			})
			.catch(fail);
	};
	const play = (r: Recording) => api.playRecording(r.id).then(() => notify(t('Wiedergabe gestartet'))).catch(fail);
	if (!recs) return <div className="wi-spin static" />;
	if (!recs.length) return <p className="dim">{t('Keine Aufnahmen')}</p>;
	const total = recs.reduce((s, r) => s + r.size, 0);
	return (
		<>
			<p className="dim">{t('{n} Aufnahmen, {size}', { n: recs.length, size: bytes(total) })}</p>
			<table className="wi-table">
				<thead>
					<tr>
						<th>{t('Wann')}</th>
						<th>{t('Sendung')}</th>
						<th>{t('Sender')}</th>
						<th>{t('Dauer')}</th>
						<th>{t('Größe')}</th>
						<th />
					</tr>
				</thead>
				<tbody>
					{recs.map((r) => (
						<tr key={r.id}>
							<td className="nowrap">
								{shortDate(r.start)} {hhmm(r.start)}
							</td>
							<td>
								{r.recording && <span className="tag rec">{t('läuft')}</span>} {r.title}
								{r.subtitle && <span className="dim"> · {r.subtitle}</span>}
							</td>
							<td>{r.channelName}</td>
							<td className="nowrap">{minutes(r.duration)}</td>
							<td className="nowrap">{bytes(r.size)}</td>
							<td className="nowrap">
								<button className="small" onClick={() => play(r)}>
									{t('Abspielen')}
								</button>{' '}
								<button className="small" disabled={r.recording} onClick={() => remove(r)}>
									{t('Löschen')}
								</button>
							</td>
						</tr>
					))}
				</tbody>
			</table>
		</>
	);
}

/* --------------------------------------------------------------- box */

function BoxPane({
	api,
	base,
	current,
	user,
	notify,
	fail,
}: {
	api: Backend;
	base: string;
	current: Current | null;
	user: string | null;
	notify: (s: string) => void;
	fail: (e: unknown) => void;
}) {
	const [info, setInfo] = useState<SystemInfo | null>(null);
	const [tuners, setTuners] = useState<Tuner[]>([]);
	const [msg, setMsg] = useState('');

	const load = useCallback(() => {
		api.systemInfo().then(setInfo).catch(fail);
		api.tuners().then(setTuners).catch(() => {});
	}, [api, fail]);
	useEffect(() => {
		load();
		const iv = window.setInterval(load, 5000);
		return () => clearInterval(iv);
	}, [load]);

	const action = (a: 'standby' | 'wakeup' | 'restart-ui' | 'reboot' | 'shutdown', ask?: string) => {
		if (ask && !confirm(t(ask))) return;
		api.system(a)
			.then(() => {
				notify(t('Erledigt'));
				window.setTimeout(load, 1500);
			})
			.catch(fail);
	};

	const send = () => {
		const text = msg.trim();
		if (!text) return;
		call(base, 'POST', '/api/webif/message', { text })
			.then(() => {
				setMsg('');
				notify(t('Nachricht gesendet'));
			})
			.catch(fail);
	};

	const up = info ? Math.floor(info.uptime / 60) : 0;
	return (
		<div className="wi-box">
			<section className="wi-card">
				<h2>{t('System')}</h2>
				{info ? (
					<dl>
						<dt>{t('Modell')}</dt>
						<dd>{info.model}</dd>
						<dt>{t('Version')}</dt>
						<dd>{info.version}</dd>
						<dt>{t('Läuft seit')}</dt>
						<dd>
							{Math.floor(up / 1440) > 0 && `${Math.floor(up / 1440)} d `}
							{Math.floor((up % 1440) / 60)} h {up % 60} min
						</dd>
						<dt>{t('CPU-Last')}</dt>
						<dd>{Math.round(info.cpuLoad * 100) / 100}</dd>
						<dt>{t('Speicher')}</dt>
						<dd>
							{t('{free} frei von {total}', { free: bytes(info.memFree), total: bytes(info.memTotal) })}
						</dd>
						{info.storage.map((s) => (
							<FragmentRow key={s.path} label={s.path} value={t('{free} frei von {total}', { free: bytes(s.free), total: bytes(s.total) })} />
						))}
						<dt>{t('Zustand')}</dt>
						<dd>{info.standby ? t('Standby') : t('Eingeschaltet')}</dd>
					</dl>
				) : (
					<div className="wi-spin static" />
				)}
			</section>
			<section className="wi-card">
				<h2>{t('Empfang')}</h2>
				{current?.channel && (
					<p>
						<b>{current.channel.name}</b>
						{current.tuner !== undefined && <span className="dim"> · {t('Tuner {n}', { n: current.tuner + 1 })}{current.remoteTuner && ` (${current.remoteTuner.box})`}</span>}
						{current.channel.source === 'iptv' && <span className="dim"> · IPTV</span>}
						{current.video?.width && (
							<span className="dim">
								{' '}
								· {current.video.width}×{current.video.height} {current.video.codec ?? ''}
							</span>
						)}
					</p>
				)}
				<ul className="wi-tuners">
					{tuners.map((x) => (
						<li key={x.index}>
							<span className="grow">
								{t('Tuner {n}', { n: x.index + 1 })}: {x.name}
								<span className="dim"> · {t(TUNER_STATE[x.state] ?? x.state)}</span>
							</span>
							{x.signal && (
								<span className={'sig' + (x.signal.locked ? ' locked' : '')}>
									<i className="bar">
										<i style={{ width: `${Math.round(x.signal.strength)}%` }} />
									</i>
									{Math.round(x.signal.strength)}% · SNR {Math.round(x.signal.snr)}%
								</span>
							)}
						</li>
					))}
				</ul>
			</section>
			<section className="wi-card">
				<h2>{t('Nachricht auf den Fernseher')}</h2>
				<div className="wi-row">
					<input
						className="wi-input grow"
						maxLength={500}
						value={msg}
						placeholder={t('Text')}
						onChange={(e) => setMsg(e.target.value)}
						onKeyDown={(e) => e.key === 'Enter' && send()}
					/>
					<button onClick={send}>{t('Senden')}</button>
				</div>
			</section>
			<AccessCard base={base} user={user} notify={notify} fail={fail} />
			<section className="wi-card">
				<h2>{t('Ein/Aus')}</h2>
				<SleepRow api={api} standby={!!info?.standby} notify={notify} fail={fail} />
				<div className="wi-row wrap">
					{info?.standby ? (
						<button onClick={() => action('wakeup')}>{t('Einschalten')}</button>
					) : (
						<button onClick={() => action('standby')}>{t('Standby')}</button>
					)}
					<button onClick={() => action('restart-ui', 'Oberfläche neu starten?')}>{t('Oberfläche neu starten')}</button>
					<button onClick={() => action('reboot', 'Box neu starten?')}>{t('Neustart')}</button>
					<button className="danger" onClick={() => action('shutdown', 'Box ausschalten? Sie ist danach nur am Gerät wieder einzuschalten.')}>
						{t('Ausschalten')}
					</button>
				</div>
			</section>
		</div>
	);
}

const TUNER_STATE: Record<string, string> = {
	idle: 'frei',
	live: 'Live',
	recording: 'Aufnahme',
	pip: 'Bild im Bild',
	epg: 'EPG',
	scan: 'Suchlauf',
	off: 'aus',
};

function FragmentRow({ label, value }: { label: string; value: string }) {
	return (
		<>
			<dt>{label}</dt>
			<dd>{value}</dd>
		</>
	);
}

/* ------------------------------------------------------ login, access */

function LoginDialog({ base, onClose, onLogin }: { base: string; onClose: () => void; onLogin: (user: string) => void }) {
	const [name, setName] = useState('root');
	const [pw, setPw] = useState('');
	const [err, setErr] = useState('');
	const [busy, setBusy] = useState(false);
	const submit = (e: React.FormEvent) => {
		e.preventDefault();
		setBusy(true);
		setErr('');
		call<{ user: string }>(base, 'POST', '/api/login', { user: name, password: pw })
			.then((w) => onLogin(w.user))
			.catch((x) => setErr(errText(x)))
			.finally(() => setBusy(false));
	};
	return (
		<div className="wi-modal" onClick={onClose}>
			<form className="wi-card wi-login" onClick={(e) => e.stopPropagation()} onSubmit={submit}>
				<h2>{t('Anmelden')}</h2>
				<p className="dim small">{t('Lesen geht ohne Anmeldung; zum Ändern (Tasten, Umschalten, Timer, Löschen, Ein/Aus) ist sie nötig.')}</p>
				<label>
					{t('Benutzer')}
					<input className="wi-input" value={name} autoComplete="username" onChange={(e) => setName(e.target.value)} />
				</label>
				<label>
					{t('Passwort')}
					<input className="wi-input" type="password" value={pw} autoFocus autoComplete="current-password" onChange={(e) => setPw(e.target.value)} />
				</label>
				{err && <p className="wi-err">{err}</p>}
				<div className="wi-row">
					<span className="grow" />
					<button type="button" onClick={onClose}>
						{t('Abbrechen')}
					</button>
					<button type="submit" className="primary" disabled={busy}>
						{t('Anmelden')}
					</button>
				</div>
			</form>
		</div>
	);
}

interface ApiToken {
	id: string;
	name: string;
	created: number;
	hint: string;
}

/* the sleep timer (system module): standby at a time */
function SleepRow({ api, standby, notify, fail }: { api: Backend; standby: boolean; notify: (s: string) => void; fail: (e: unknown) => void }) {
	const [at, setAt] = useState<number | null>(null);
	useEffect(() => {
		api.sleepTimer().then((s) => setAt(s.at), () => undefined);
		return api.subscribe((e) => e.type === 'sleep' && setAt(e.at));
	}, [api]);
	const set = (v: string) => {
		if (!v) return;
		const req = v === 'off' ? { off: true } : v === 'end' ? { end: true } : { minutes: Number(v) };
		const go = (b: { at?: number; minutes?: number; off?: boolean }) =>
			api.setSleep(b).then(
				(s) => {
					setAt(s.at);
					notify(s.at ? t('Sleeptimer: Standby um {time}', { time: hhmm(s.at) }) : t('Sleeptimer aus'));
				},
				fail,
			);
		if ('end' in req) {
			// the end of the programme on air
			api.current()
				.then((c) => (c.channel && c.state === 'live' ? api.nowNext([c.channel.id]) : []))
				.then((nn) => {
					// in its last minute the next one
					const n = nn[0];
					const ev = n?.now && n.now.start + n.now.duration > Date.now() / 1000 + 60 ? n.now : n?.next;
					if (!ev) return notify(t('Keine laufende Sendung'));
					go({ at: ev.start + ev.duration });
				})
				.catch(fail);
		} else go(req);
	};
	if (standby) return null;
	return (
		<div className="wi-row wrap">
			<span className="grow">
				{t('Sleeptimer')}: {at ? t('Standby um {time}', { time: hhmm(at) }) : t('aus')}
			</span>
			<select value="" onChange={(e) => set(e.target.value)}>
				<option value="">{t('Stellen …')}</option>
				<option value="end">{t('Ende der Sendung')}</option>
				{[15, 30, 45, 60, 90, 120].map((m) => (
					<option key={m} value={m}>
						{t('In {n} Minuten', { n: m })}
					</option>
				))}
				{at && <option value="off">{t('Aus')}</option>}
			</select>
		</div>
	);
}

/* copying on an http page: a selected text field and execCommand */
function copyByCommand(text: string): boolean {
	const ta = document.createElement('textarea');
	ta.value = text;
	ta.setAttribute('readonly', '');
	ta.style.position = 'fixed';
	ta.style.opacity = '0';
	document.body.appendChild(ta);
	ta.select();
	let ok = false;
	try {
		ok = document.execCommand('copy');
	} catch {
		ok = false;
	}
	ta.remove();
	return ok;
}

/* API tokens for port 8090 (an MCP server, scripts) and the password */
function AccessCard({ base, user, notify, fail }: { base: string; user: string | null; notify: (s: string) => void; fail: (e: unknown) => void }) {
	const [tokens, setTokens] = useState<ApiToken[]>([]);
	const [name, setName] = useState('');
	const [made, setMade] = useState<{ id: string; name: string; token: string } | null>(null);
	const [pw, setPw] = useState({ a: '', b: '' });

	const load = useCallback(() => call<ApiToken[]>(base, 'GET', '/api/tokens').then(setTokens).catch(() => {}), [base]);
	useEffect(() => {
		load();
	}, [load]);

	const create = () => {
		const n = name.trim();
		if (!n) return;
		call<ApiToken & { token: string }>(base, 'POST', '/api/tokens', { name: n })
			.then((tk) => {
				setMade({ id: tk.id, name: tk.name, token: tk.token });
				setName('');
				load();
			})
			.catch(fail);
	};
	const remove = (tk: ApiToken) => {
		if (!confirm(t('Token „{name}“ widerrufen? Wer es nutzt, hat danach keinen Zugang mehr.', { name: tk.name }))) return;
		call(base, 'DELETE', `/api/tokens/${tk.id}`)
			.then(() => {
				notify(t('Token widerrufen'));
				// its one-time display goes with it
				setMade((m) => (m && m.id === tk.id ? null : m));
				load();
			})
			.catch(fail);
	};
	const copy = (text: string) => {
		const done = (ok: boolean) => notify(ok ? t('Kopiert') : t('Kopieren geht hier nicht – bitte markieren'));
		// navigator.clipboard exists on https and localhost only; the box is http
		if (navigator.clipboard && window.isSecureContext) {
			navigator.clipboard.writeText(text).then(
				() => done(true),
				() => done(copyByCommand(text)),
			);
		} else done(copyByCommand(text));
	};
	const setPassword = () => {
		if (pw.a !== pw.b) return notify(t('Die Passwörter sind verschieden'));
		call(base, 'PUT', '/api/login', { password: pw.a })
			.then(() => {
				setPw({ a: '', b: '' });
				notify(t('Passwort geändert'));
			})
			.catch(fail);
	};
	const api8090 = `http://${location.hostname}:8090/api/`;

	return (
		<section className="wi-card">
			<h2>{t('Zugang')}</h2>
			<p className="dim small">
				{t('API-Tokens öffnen die ganze API auf Port 8090 für ein Programm im Netz, etwa einen MCP-Server: als Kopfzeile')}{' '}
				<code>Authorization: Bearer …</code> {t('oder')} <code>?token=…</code>.
			</p>
			{made && (
				<div className="wi-made">
					<p>
						<b>{t('Token für „{name}“:', { name: made.name })}</b> {t('Es wird nur jetzt angezeigt.')}
					</p>
					<div className="wi-row">
						<code className="grow wi-token">{made.token}</code>
						<button className="small" onClick={() => copy(made.token)}>
							{t('Kopieren')}
						</button>
					</div>
					<p className="dim small">
						<code>
							curl -H "Authorization: Bearer {made.token}" {api8090}current
						</code>
					</p>
					<button className="small" onClick={() => setMade(null)}>
						{t('Fertig')}
					</button>
				</div>
			)}
			<ul className="wi-tuners">
				{tokens.map((tk) => (
					<li key={tk.id}>
						<span className="grow">
							{tk.name} <span className="dim">· …{tk.hint} · {shortDate(tk.created)} {hhmm(tk.created)}</span>
						</span>
						<button className="small" onClick={() => remove(tk)}>
							{t('Widerrufen')}
						</button>
					</li>
				))}
				{!tokens.length && <li className="dim">{t('Keine Tokens: Port 8090 ist nur für die Box selbst offen')}</li>}
			</ul>
			<div className="wi-row" style={{ marginTop: 10 }}>
				<input
					className="wi-input grow"
					maxLength={60}
					value={name}
					placeholder={t('Name, z. B. MCP')}
					onChange={(e) => setName(e.target.value)}
					onKeyDown={(e) => e.key === 'Enter' && create()}
				/>
				<button onClick={create}>{t('Token erzeugen')}</button>
			</div>
			{user && (
				<>
					<h3>{t('Passwort für {user}', { user })}</h3>
					<div className="wi-row wrap">
						<input
							className="wi-input grow"
							type="password"
							autoComplete="new-password"
							placeholder={t('Neues Passwort')}
							value={pw.a}
							onChange={(e) => setPw({ ...pw, a: e.target.value })}
						/>
						<input
							className="wi-input grow"
							type="password"
							autoComplete="new-password"
							placeholder={t('Wiederholen')}
							value={pw.b}
							onChange={(e) => setPw({ ...pw, b: e.target.value })}
						/>
						<button disabled={pw.a.length < 3} onClick={setPassword}>
							{t('Ändern')}
						</button>
					</div>
				</>
			)}
		</section>
	);
}
