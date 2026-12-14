/* The programme guide: channels down, time across.
 *
 * The grid is one focusable element that keeps its own row and time cursor
 * (thousands of programmes cannot each be a DOM focus). Only rows and
 * programmes inside the view are rendered.
 *
 *   LEFT/RIGHT  previous/next programme   UP/DOWN   channel
 *   CH±         page of channels          OK        details / watch
 *   red         record                    green     remind
 *   yellow      next day                  blue      search
 */
import { useCallback, useEffect, useLayoutEffect, useMemo, useRef, useState } from 'react';
import { CalendarDays, ListFilter, Search } from 'lucide-react';
import type { Bouquet, Channel, EpgEvent } from '../api/types';
import { useApp } from '../lib/store';
import { useActions } from '../nav/NavProvider';
import { focusById } from '../nav/spatial';
import { Group, Layer, Nav } from '../components/Nav';
import { Badge, ChannelLogo, ColorKeys, Empty, ErrorState, Spinner } from '../components/display';
import { Picker } from '../components/controls';
import { Keyboard } from '../components/Keyboard';
import { VirtualList } from '../components/VirtualList';
import { EventDetails } from './EventDetails';
import { dayLabel, hhmm, longDate } from '../lib/format';
import { useNow } from '../lib/hooks';
import { t } from '../lib/i18n';
import { bouquetName, groupOf, inGroup, type BouquetGroup, listOf, modeOf, offered } from '../lib/bouquets';
import './Guide.css';

const ROW = 4.5; // rem
const MIN_REM = 0.4; // 30 min = 12 rem
const HALF = 1800;
const DAY = 86400;

function remPx(): number {
	return parseFloat(getComputedStyle(document.documentElement).fontSize) || 16;
}

function dayStart(t: number): number {
	const d = new Date(t * 1000);
	d.setHours(0, 0, 0, 0);
	return d.getTime() / 1000;
}

export function Guide({ channelId, search }: { channelId?: string; search?: boolean }) {
	const app = useApp();
	const { api } = app;
	const now = useNow(30000) / 1000;
	const [bouquets, setBouquets] = useState<Bouquet[]>([]);
	const [bouquetId, setBouquetId] = useState<string>();
	const [channels, setChannels] = useState<Channel[]>();
	const [error, setError] = useState<Error>();
	const [events, setEvents] = useState<Record<string, EpgEvent[]>>({});
	const loaded = useRef<Map<string, number>>(new Map());
	const [row, setRow] = useState(0);
	const [cursor, setCursor] = useState(() => Math.floor(Date.now() / 1000));
	const [winStart, setWinStart] = useState(() => Math.floor(Date.now() / 1000 / HALF) * HALF - HALF);
	const [details, setDetails] = useState<EpgEvent | null>(null);
	const [bqPicker, setBqPicker] = useState(false);
	// the picker shows the favourite lists; the provider lists behind one entry
	const [bqGroup, setBqGroup] = useState<BouquetGroup>('favorites');
	const [searching, setSearching] = useState(!!search);
	const [results, setResults] = useState<EpgEvent[] | null>(null);
	const [resultIndex, setResultIndex] = useState(0);
	const [query, setQuery] = useState('');
	const view = useRef<HTMLDivElement>(null);
	const [viewSize, setViewSize] = useState({ w: 0, h: 0 });
	const [focused, setFocused] = useState(false);

	const rem = remPx();
	const span = viewSize.w ? Math.floor(viewSize.w / (MIN_REM * rem)) * 60 : 4 * 3600;
	const rowsVisible = Math.max(1, Math.floor(viewSize.h / (ROW * rem)));
	const [top, setTop] = useState(0);

	useLayoutEffect(() => {
		const measure = () => view.current && setViewSize({ w: view.current.clientWidth, h: view.current.clientHeight });
		measure();
		window.addEventListener('resize', measure);
		return () => window.removeEventListener('resize', measure);
	}, [channels]);

	// lists, then the channels of the chosen one
	useEffect(() => {
		// the lists of the mode on air (IPTV, else TV)
		const ch = app.current?.channel;
		const mode = modeOf(ch) === 'iptv' ? 'iptv' : 'tv';
		api.bouquets(mode).then(async (all) => {
			const l = offered(all);
			setBouquets(l);
			// the list of the channel on air, else favourites, else all
			const own = ch && !ch.radio ? await listOf(api, ch, l) : undefined;
			const fav = l.find((b) => b.kind === 'favorites' && b.count > 0);
			setBouquetId(own?.id ?? fav?.id ?? l.find((b) => b.kind === 'all')?.id ?? l[0]?.id);
		}, setError);
		// eslint-disable-next-line react-hooks/exhaustive-deps -- once, with the channel at opening
	}, [api]);

	useEffect(() => {
		if (!bouquetId) return;
		setChannels(undefined);
		setEvents({});
		loaded.current.clear();
		api.channels(bouquetId).then((l) => {
			setChannels(l);
			const want = channelId ?? app.current?.channel?.id;
			const i = want ? l.findIndex((c) => c.id === want) : -1;
			setRow(Math.max(0, i));
			setTop(Math.max(0, i - 2));
		}, setError);
		// eslint-disable-next-line react-hooks/exhaustive-deps
	}, [api, bouquetId]);

	// keep the cursor row on screen
	useEffect(() => {
		setTop((t) => {
			if (row < t) return row;
			if (row >= t + rowsVisible) return row - rowsVisible + 1;
			return t;
		});
	}, [row, rowsVisible]);

	// programmes of the rows in view, a day around the window at a time
	const firstRow = Math.max(0, top - 2);
	const lastRow = Math.min(channels?.length ?? 0, top + rowsVisible + 3);
	useEffect(() => {
		if (!channels?.length) return;
		const from = dayStart(winStart) - 4 * 3600;
		const to = from + DAY + 8 * 3600;
		const need = channels.slice(firstRow, lastRow).filter((c) => (loaded.current.get(c.id) ?? -1) !== from);
		if (!need.length) return;
		// marked only once the request goes out: a run cancelled by the next
		// render must leave its rows to that one
		const timer = window.setTimeout(() => {
			need.forEach((c) => loaded.current.set(c.id, from));
			api.grid(need.map((c) => c.id), from, to).then(
				(g) => setEvents((e) => ({ ...e, ...g })),
				() => need.forEach((c) => loaded.current.delete(c.id)),
			);
		}, 80);
		return () => window.clearTimeout(timer);
	}, [api, channels, firstRow, lastRow, winStart]);

	const rowEvents = useCallback((i: number) => (channels?.[i] ? events[channels[i].id] ?? [] : []), [channels, events]);

	const at = (list: EpgEvent[], t: number) => list.find((e) => e.start <= t && e.start + e.duration > t);
	const selected = channels ? at(rowEvents(row), cursor) : undefined;

	// move the window only when the target lies wholly outside it
	const showSpan = (start: number, end: number) => {
		setWinStart((w) => {
			if (end <= w) return Math.floor(start / HALF) * HALF;
			if (start >= w + span) return Math.floor(start / HALF) * HALF - HALF;
			return w;
		});
	};

	const stepEvent = (d: number): boolean => {
		const list = rowEvents(row);
		const cur = at(list, cursor);
		const target = cur
			? list[list.indexOf(cur) + d]
			: d > 0
				? list.find((e) => e.start > cursor)
				: [...list].reverse().find((e) => e.start + e.duration <= cursor);
		if (!target) {
			// no data there: walk the clock in half hours
			const t = cursor + d * HALF;
			setCursor(t);
			showSpan(t, t + 1);
			return true;
		}
		const end = target.start + target.duration;
		// nothing earlier than an hour before this morning
		if (end < dayStart(now) - 3600) return true;
		// a programme that began before the window is entered at the window's edge
		const inWindow = target.start < winStart && end > winStart ? winStart : target.start;
		setCursor(inWindow);
		showSpan(target.start, end);
		return true;
	};

	const gotoDay = (offset: number) => {
		const base = dayStart(cursor) + offset * DAY;
		const today = dayStart(now);
		if (base < today || base > today + 7 * DAY) return;
		const t = base === today ? now : base + 20 * 3600 + 15 * 60; // prime time
		setCursor(t);
		setWinStart(Math.floor(t / HALF) * HALF - (base === today ? HALF : 0));
	};

	const record = (type: 'record' | 'zap') => {
		const ev = selected;
		const ch = channels?.[row];
		if (!ev || !ch) return;
		if (ev.start + ev.duration <= now) return app.toast(t('Diese Sendung ist vorbei'));
		api.addTimer({ type, channelId: ch.id, eventId: ev.id, start: ev.start - (type === 'record' ? 120 : 30), end: ev.start + ev.duration + (type === 'record' ? 600 : 0), title: ev.title, repeat: 'once' }).then(
			() => app.toast(type === 'record' ? t('Aufnahme von „{title}“ geplant', { title: ev.title }) : t('Erinnerung an „{title}“ gesetzt', { title: ev.title }), 'ok'),
			(e) => app.toast(e.message, 'error'),
		);
	};

	const runSearch = (q: string) => {
		setQuery(q);
		setResults(null);
		setResultIndex(0);
		if (!q.trim()) return;
		api.searchEpg(q).then(setResults, (e) => {
			app.toast(e.message, 'error');
			setResults([]);
		});
	};

	useActions((e) => {
		if (details || bqPicker || searching) return;
		switch (e.action) {
			case 'back':
				if (query) {
					setQuery('');
					setResults(null);
					return true;
				}
				app.back();
				return true;
			case 'blue':
				setSearching(true);
				return true;
			case 'yellow':
				if (!query) gotoDay(1);
				return true;
			case 'guide':
				app.toTv();
				return true;
		}
	});

	const days = useMemo(() => Array.from({ length: 8 }, (_, i) => dayStart(now) + i * DAY), [now]);
	const bouquet = bouquets.find((b) => b.id === bouquetId);
	const pxPerSec = (MIN_REM * rem) / 60;
	const nowX = (now - winStart) * pxPerSec;
	const byId = useMemo(() => new Map((channels ?? []).map((c) => [c.id, c])), [channels]);

	return (
		<Layer priority={5} className="page guide" help={query ? 'guide/search' : 'guide'}>
			<header className="guide__head">
				<div className="guide__title">
					<CalendarDays className="guide__title-icon" />
					<h1>{query ? t('Suche: „{query}“', { query }) : t('TV-Programm')}</h1>
				</div>
				{!query && (
					<Group id="guide-days" className="guide__days">
						<Nav id="bq" className="chip chip--icon" onOk={() => {
							setBqGroup(bouquet ? groupOf(bouquet) : 'favorites');
							setBqPicker(true);
						}}>
							<ListFilter />
							{bouquet ? bouquetName(bouquet) : t('Liste')}
						</Nav>
						{days.map((d, i) => (
							<Nav
								key={d}
								id={`day-${i}`}
								className={`chip ${dayStart(cursor) === d ? 'chip--on' : ''}`}
								onOk={() => {
									gotoDay(Math.round((d - dayStart(cursor)) / DAY));
									focusById('grid');
								}}
							>
								{dayLabel(d)}
							</Nav>
						))}
						<Nav id="search" className="chip chip--icon" onOk={() => setSearching(true)}>
							<Search />
							{t('Suchen')}
						</Nav>
					</Group>
				)}
			</header>

			{query ? (
				<div className="guide__results">
					{!results ? (
						<Spinner label={t('Suche läuft …')} />
					) : !results.length ? (
						<Empty icon={Search} title={t('Nichts gefunden')} text={t('In den nächsten Tagen läuft nichts mit „{query}“ im Titel.', { query })} />
					) : (
						<VirtualList
							id="results"
							items={results}
							index={resultIndex}
							onIndex={setResultIndex}
							rowHeight={5}
							autoFocus
							onOk={(ev) => setDetails(ev)}
							renderRow={(ev, _i, sel) => {
								const ch = byId.get(ev.channelId);
								const running = ev.start <= now && ev.start + ev.duration > now;
								return (
									<div className={`sres ${sel ? 'sres--sel' : ''}`}>
										<span className="sres__when num">
											<span>{dayLabel(ev.start)}</span>
											<strong>{hhmm(ev.start)}</strong>
										</span>
										{ch && <ChannelLogo channel={ch} size="sm" />}
										<span className="sres__text">
											<span className="sres__title clip">{ev.title}</span>
											<span className="sres__sub clip">{[ch?.name, ev.subtitle].filter(Boolean).join(' · ')}</span>
										</span>
										{running && <Badge kind="live">{t('Jetzt')}</Badge>}
									</div>
								);
							}}
						/>
					)}
				</div>
			) : error ? (
				<ErrorState error={error} />
			) : !channels ? (
				<Spinner label={t('Programm wird geladen …')} />
			) : !channels.length ? (
				<Empty title={t('Keine Sender in dieser Liste')} />
			) : (
				<>
					<div className="guide__ruler">
						<div className="guide__ruler-pad">
							<span className="guide__date">{longDate(new Date(cursor * 1000))}</span>
						</div>
						<div className="guide__times">
							{Array.from({ length: Math.ceil(span / HALF) + 1 }, (_, i) => winStart + i * HALF).map((t) => (
								<span key={t} className="guide__time num" style={{ transform: `translateX(${(t - winStart) * pxPerSec}px)` }}>
									{hhmm(t)}
								</span>
							))}
							{nowX >= 0 && nowX <= viewSize.w && <span className="guide__now-flag num" style={{ transform: `translateX(${nowX}px)` }}>{hhmm(now)}</span>}
						</div>
					</div>

					<Nav
						id="grid"
						className={`grid ${focused ? 'grid--focused' : ''}`}
						autoFocus
						role="grid"
						onFocus={() => setFocused(true)}
						onBlur={() => setFocused(false)}
						onAction={(e) => {
							switch (e.action) {
								case 'left':
									return stepEvent(-1);
								case 'right':
									return stepEvent(1);
								case 'up':
									if (row === 0) return false;
									setRow(row - 1);
									return true;
								case 'down':
									if (row >= channels.length - 1) return true;
									setRow(row + 1);
									return true;
								case 'chUp':
									setRow(Math.max(0, row - rowsVisible));
									return true;
								case 'chDown':
									setRow(Math.min(channels.length - 1, row + rowsVisible));
									return true;
								case 'ok':
									if (selected) setDetails(selected);
									return true;
								case 'red':
								case 'record':
									// RECORD as red: the selected programme, not the live channel
									if (!app.has('timers')) return false;
									record('record');
									return true;
								case 'green':
									if (!app.has('timers')) return false;
									record('zap');
									return true;
							}
						}}
					>
						<div className="grid__body">
							<div className="grid__channels">
								<div className="grid__inner" style={{ transform: `translateY(${-top * ROW * rem}px)` }}>
									{channels.slice(firstRow, lastRow).map((c, k) => {
										const i = firstRow + k;
										return (
											<div key={c.id} className={`gch ${i === row ? 'gch--sel' : ''}`} style={{ transform: `translateY(${i * ROW * rem}px)`, height: ROW * rem }}>
												<span className="gch__num num">{c.number}</span>
												<ChannelLogo channel={c} size="sm" />
												<span className="gch__name clip">{c.name}</span>
											</div>
										);
									})}
								</div>
							</div>
							<div className="grid__view" ref={view}>
								<div className="grid__inner" style={{ transform: `translateY(${-top * ROW * rem}px)` }}>
									{channels.slice(firstRow, lastRow).map((c, k) => {
										const i = firstRow + k;
										const list = events[c.id];
										const visible = (list ?? []).filter((e) => e.start + e.duration > winStart && e.start < winStart + span);
										return (
											<div key={c.id} className="grow" style={{ transform: `translateY(${i * ROW * rem}px)`, height: ROW * rem }}>
												{!list && <span className="grow__loading" />}
												{list && !visible.length && <span className="gev gev--empty" style={{ left: 0, width: '100%' }}>{t('Keine Daten')}</span>}
												{visible.map((ev) => {
													const x0 = Math.max(0, (ev.start - winStart) * pxPerSec);
													const x1 = Math.min(viewSize.w, (ev.start + ev.duration - winStart) * pxPerSec);
													const sel = i === row && selected === ev;
													const past = ev.start + ev.duration <= now;
													const live = ev.start <= now && !past;
													return (
														<span key={ev.id} className={`gev ${sel ? 'gev--sel' : ''} ${past ? 'gev--past' : ''} ${live ? 'gev--live' : ''}`} style={{ left: x0, width: Math.max(0, x1 - x0) }}>
															<span className="gev__title">{ev.title}</span>
															<span className="gev__time num">{hhmm(ev.start)}</span>
															{live && <span className="gev__progress" style={{ transform: `scaleX(${(now - ev.start) / ev.duration})` }} />}
														</span>
													);
												})}
											</div>
										);
									})}
								</div>
								{nowX >= 0 && nowX <= viewSize.w && <span className="grid__now" style={{ transform: `translateX(${nowX}px)` }} />}
							</div>
						</div>
					</Nav>

					<footer className="guide__foot">
						{selected ? (
							<div className="guide__detail" key={selected.id}>
								<span className="guide__detail-when num muted">
									{dayLabel(selected.start)} · {hhmm(selected.start)} – {hhmm(selected.start + selected.duration)} · {channels[row]?.name}
								</span>
								<span className="guide__detail-title clip">{selected.title}{selected.subtitle ? <span className="muted"> · {selected.subtitle}</span> : null}</span>
								<span className="guide__detail-desc clip muted">{selected.description}</span>
							</div>
						) : (
							<div className="guide__detail dim">{t('Keine Sendung ausgewählt')}</div>
						)}
						<ColorKeys red={app.has('timers') ? t('Aufnehmen') : undefined} green={app.has('timers') ? t('Erinnern') : undefined} yellow={t('Nächster Tag')} blue={t('Suchen')} />
					</footer>
				</>
			)}

			{details && <EventDetails event={details} channel={byId.get(details.channelId)} onClose={() => setDetails(null)} />}
			{bqPicker && (
				<Picker
					title={t('Liste')}
					key={bqGroup}
					options={[
						...(bqGroup === 'provider' ? [{ value: '=favorites', label: '‹ ' + t('Favoriten') }] : []),
						...inGroup(bouquets, bqGroup).map((b) => ({ value: b.id, label: `${bouquetName(b)} (${b.count})` })),
						...(bqGroup === 'favorites' && inGroup(bouquets, 'provider').length ? [{ value: '=provider', label: t('Anbieter-Listen') + ' ›' }] : []),
					]}
					value={bouquetId}
					onClose={() => setBqPicker(false)}
					onPick={(id) => {
						if (id === '=favorites' || id === '=provider') return setBqGroup(id.slice(1) as BouquetGroup);
						setBqPicker(false);
						setBouquetId(id);
					}}
				/>
			)}
			{searching && (
				<Keyboard
					title={t('Sendungen suchen')}
					value={query}
					kind="text"
					onCancel={() => setSearching(false)}
					onDone={(v) => {
						setSearching(false);
						runSearch(v.trim());
					}}
				/>
			)}
		</Layer>
	);
}
