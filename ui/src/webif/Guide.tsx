/* The web interface's programme guide: the channels of a list against the
 * time (GET /api/epg/grid), 4 hours wide, scrolled by 2 hours or a day;
 * a programme opens its details (an overlay) with zap and record. */
import { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import type { Backend } from '../api/backend';
import type { Channel, Current, EpgEvent, Timer } from '../api/types';
import { dayLabel, hhmm, minutes } from '../lib/format';
import { t } from '../lib/i18n';
import { BouquetSelect, useBouquets } from './picker';
import { PROBLEM } from './Webif';

const HOURS = 4;
const PX_MIN = 5; // one minute, px: 4 hours = 1200 px
const PAGE = 40; // channels shown, more on demand
const BATCH = 20; // channels per grid request

/** the half hour at or before t (s) */
const halfHour = (t: number) => Math.floor(t / 1800) * 1800;

export function GuidePane({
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
	// starts with the list of the channel on air
	const list = useBouquets(api, fail, current?.channel ?? null, current?.bouquet);
	const [channels, setChannels] = useState<Channel[]>([]);
	const [shown, setShown] = useState(PAGE);
	const [from, setFrom] = useState(() => halfHour(Date.now() / 1000));
	const [grid, setGrid] = useState<Record<string, EpgEvent[]>>({});
	const [loading, setLoading] = useState(false);
	const [sel, setSel] = useState<{ ev: EpgEvent; ch: Channel } | null>(null);
	const [timers, setTimers] = useState<Timer[]>([]);
	const [nowS, setNowS] = useState(() => Date.now() / 1000);
	const scroller = useRef<HTMLDivElement>(null);
	const to = from + HOURS * 3600;

	// Esc closes the details
	useEffect(() => {
		if (!sel) return;
		const onKey = (e: KeyboardEvent) => e.key === 'Escape' && setSel(null);
		window.addEventListener('keydown', onKey);
		return () => window.removeEventListener('keydown', onKey);
	}, [sel]);

	useEffect(() => {
		const iv = window.setInterval(() => setNowS(Date.now() / 1000), 30000);
		return () => clearInterval(iv);
	}, []);

	useEffect(() => {
		setShown(PAGE);
		setSel(null);
		if (!list.bouquet) return setChannels([]);
		api.channels(list.bouquet).then(setChannels).catch(fail);
	}, [api, list.bouquet, fail]);

	const visible = useMemo(() => channels.slice(0, shown), [channels, shown]);

	// the programmes of the visible channels, in batches
	useEffect(() => {
		let gone = false;
		setGrid({});
		setLoading(true);
		(async () => {
			const all: Record<string, EpgEvent[]> = {};
			for (let i = 0; i < visible.length && !gone; i += BATCH) {
				const g = await api.grid(visible.slice(i, i + BATCH).map((c) => c.id), from, to).catch(() => ({}) as Record<string, EpgEvent[]>);
				Object.assign(all, g);
				if (!gone) setGrid({ ...all });
			}
			if (!gone) setLoading(false);
		})();
		return () => {
			gone = true;
		};
	}, [api, visible, from, to]);

	const loadTimers = useCallback(() => api.timers().then(setTimers).catch(() => {}), [api]);
	useEffect(() => {
		loadTimers();
	}, [loadTimers]);
	const planned = useMemo(() => new Set(timers.filter((x) => x.eventId && x.state !== 'done').map((x) => x.eventId)), [timers]);

	const zap = (c: Channel) =>
		api.zap(c.id)
			.then((cur) => {
				onZap(cur);
				// scrambled: the softcam or the CI module only begins now
				if (cur.problem && cur.problem !== 'scrambled') notify(t('{name}: {problem}', { name: c.name, problem: cur.message ?? t(PROBLEM[cur.problem]) }), true);
				else notify(t('Umgeschaltet auf {name}', { name: c.name }));
			})
			.catch(fail);
	const record = (ev: EpgEvent, ch: Channel) =>
		api.addTimer({ type: 'record', channelId: ch.id, eventId: ev.id, start: ev.start, end: ev.start + ev.duration, title: ev.title, repeat: 'once' })
			.then(() => {
				notify(t('Aufnahme geplant: {title}', { title: ev.title }));
				loadTimers();
			})
			.catch(fail);

	// days for the day choice: today and the next 6
	const days = useMemo(() => {
		const d0 = new Date();
		d0.setHours(0, 0, 0, 0);
		return Array.from({ length: 7 }, (_, i) => d0.getTime() / 1000 + i * 86400);
	}, []);
	const dayOf = (s: number) => {
		const d = new Date(s * 1000);
		d.setHours(0, 0, 0, 0);
		return d.getTime() / 1000;
	};
	const setDay = (day: number) => {
		// the same time of day on the chosen day; today: from now
		const tod = from - dayOf(from);
		const next = day + tod;
		setFrom(next < halfHour(Date.now() / 1000) ? halfHour(Date.now() / 1000) : next);
	};

	const ticks = Array.from({ length: HOURS * 2 }, (_, i) => from + i * 1800);
	const x = (s: number) => ((s - from) / 60) * PX_MIN;
	const width = HOURS * 60 * PX_MIN;
	const nowX = nowS >= from && nowS < to ? x(nowS) : null;

	return (
		<div className="wi-guide">
			<div className="wi-row wrap">
				<BouquetSelect list={list} />
				<select value={dayOf(from)} onChange={(e) => setDay(Number(e.target.value))}>
					{days.map((d) => (
						<option key={d} value={d}>
							{dayLabel(d)}
						</option>
					))}
				</select>
				<button onClick={() => setFrom((f) => f - 7200)}>◀ 2 h</button>
				<button onClick={() => setFrom(halfHour(Date.now() / 1000))}>{t('Jetzt')}</button>
				<button onClick={() => setFrom((f) => f + 7200)}>2 h ▶</button>
				{loading && <span className="dim small">{t('lädt …')}</span>}
			</div>
			<div className="wi-grid" ref={scroller}>
				<div className="wi-grid__inner" style={{ width: width + 180 }}>
					<div className="wi-grid__head">
						<div className="wi-grid__corner">{dayLabel(from)}</div>
						<div className="wi-grid__times" style={{ width }}>
							{ticks.map((tk) => (
								<span key={tk} style={{ left: x(tk) }}>
									{hhmm(tk)}
								</span>
							))}
						</div>
					</div>
					{visible.map((ch) => (
						<div key={ch.id} className={'wi-grid__row' + (current?.channel?.id === ch.id ? ' live' : '')}>
							<div className="wi-grid__ch" title={t('Umschalten')} onClick={() => zap(ch)}>
								<span className="num">{ch.number}</span> {ch.name}
							</div>
							<div className="wi-grid__events" style={{ width }}>
								{(grid[ch.id] ?? [])
									.filter((ev) => ev.start < to && ev.start + ev.duration > from)
									.map((ev) => {
										const l = Math.max(0, x(ev.start));
										const r = Math.min(width, x(ev.start + ev.duration));
										const running = ev.start <= nowS && ev.start + ev.duration > nowS;
										return (
											<div
												key={ev.id}
												className={
													'wi-grid__ev' +
													(running ? ' now' : '') +
													(planned.has(ev.id) ? ' rec' : '') +
													(sel?.ev.id === ev.id ? ' sel' : '')
												}
												style={{ left: l, width: Math.max(2, r - l - 2) }}
												title={`${hhmm(ev.start)} ${ev.title}`}
												onClick={() => setSel({ ev, ch })}
											>
												<b>{ev.title}</b>
												<span>{hhmm(ev.start)}</span>
											</div>
										);
									})}
								{grid[ch.id] && !grid[ch.id].length && <div className="wi-grid__none">{t('Keine Programmdaten')}</div>}
							</div>
						</div>
					))}
					{nowX !== null && <div className="wi-grid__now" style={{ left: 180 + nowX }} />}
				</div>
			</div>
			{channels.length > shown && (
				<div className="wi-row">
					<button onClick={() => setShown((n) => n + PAGE)}>
						{t('Weitere Sender ({n} von {total})', { n: shown, total: channels.length })}
					</button>
				</div>
			)}
			{sel && (
				<div className="wi-modal" onClick={() => setSel(null)}>
					<section className="wi-card wi-guide__detail" onClick={(e) => e.stopPropagation()}>
						<div className="wi-row">
							<h2 className="grow">{sel.ev.title}</h2>
							<button className="small" onClick={() => setSel(null)}>
								✕
							</button>
						</div>
						<p className="dim">
							{sel.ch.name} · {dayLabel(sel.ev.start)} {hhmm(sel.ev.start)}–{hhmm(sel.ev.start + sel.ev.duration)} · {minutes(sel.ev.duration)}
							{sel.ev.genre ? ' · ' + sel.ev.genre : ''}
						</p>
						{sel.ev.subtitle && <p>{sel.ev.subtitle}</p>}
						{sel.ev.description && <p className="wi-guide__desc">{sel.ev.description}</p>}
						<div className="wi-row">
							<button onClick={() => zap(sel.ch)}>{t('Umschalten')}</button>
							{planned.has(sel.ev.id) ? (
								<span className="tag rec">{t('geplant')}</span>
							) : sel.ev.start + sel.ev.duration > nowS ? (
								<button className="rec" onClick={() => record(sel.ev, sel.ch)}>
									⏺ {t('Aufnehmen')}
								</button>
							) : null}
						</div>
					</section>
				</div>
			)}
		</div>
	);
}
