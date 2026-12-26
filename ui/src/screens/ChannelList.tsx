/* Channel list overlay over live TV: lists on the left, channels in the
 * middle, the highlighted channel's programme on the right. It shows the
 * lists of one mode (TV, radio, IPTV; RADIO and TV switch it), the rail
 * one group of them (lib/bouquets.ts): the favourites (evo's, neutrino's
 * ubouquets.xml, all channels) or, on yellow, the provider lists. */
import { memo, useCallback, useEffect, useMemo, useRef, useState } from 'react';
import { Cable, FolderHeart, Globe, GripVertical, Heart, LayoutList, Lock, Radio as RadioIcon, Satellite, Search, Star, TowerControl, Trash2 } from 'lucide-react';
import type { LucideIcon } from 'lucide-react';
import type { Bouquet, Channel, EpgEvent, ListMode, NowNext } from '../api/types';
import { useApp } from '../lib/store';
import { useActions } from '../nav/NavProvider';
import { focusById } from '../nav/spatial';
import { Group, Layer } from '../components/Nav';
import { VirtualList } from '../components/VirtualList';
import { Badge, ChannelLogo, ColorKeys, Empty, ErrorState, Progress, Spinner } from '../components/display';
import { Keyboard } from '../components/Keyboard';
import { Confirm } from '../components/Dialog';
import { hhmm, minutes, progress } from '../lib/format';
import { useNow } from '../lib/hooks';
import { t } from '../lib/i18n';
import { bouquetName, GROUP_LABEL, groupOf, inGroup, type BouquetGroup, offered } from '../lib/bouquets';
import './ChannelList.css';

const ICONS: Record<string, LucideIcon> = {
	favorites: Heart,
	all: LayoutList,
	sat: Satellite,
	cable: Cable,
	terrestrial: TowerControl,
	iptv: Globe,
	user: FolderHeart,
};

function iconOf(b: Bouquet): LucideIcon {
	if (b.radio) return RadioIcon;
	if (b.kind === 'provider' || b.kind === 'iptv') return ICONS[b.source ?? 'sat'] ?? LayoutList;
	return ICONS[b.kind] ?? LayoutList;
}

/** the list a group opens with: favourites with channels, else all channels */
function firstOf(l: Bouquet[], g: BouquetGroup): string | undefined {
	const in_ = inGroup(l, g);
	if (g === 'favorites') return (in_.find((b) => b.kind === 'favorites' && b.count > 0) ?? in_.find((b) => b.kind === 'all') ?? in_[0] ?? l[0])?.id;
	return (in_[0] ?? l[0])?.id;
}

const editable = (b?: Bouquet) => !!b && (b.kind === 'favorites' || b.kind === 'user');

// per mode: the list last shown
let lastBouquet: Record<string, string> = {};
// per mode and group: the list last shown there
let lastInGroup: Record<string, string> = {};
// per list: the channel the highlight was on when the list was left — it
// opens there again (else on the channel that plays)
let lastChannel: Record<string, string> = {};

export function ChannelList({ mode, initialBouquet, onClose, onMode }: { mode: ListMode; initialBouquet?: string; onClose: () => void; onMode?: (mode: ListMode) => void }) {
	const app = useApp();
	const { api, current, favorites } = app;
	const ts = useNow(30000) / 1000;
	const [bouquets, setBouquets] = useState<Bouquet[]>();
	const [bouquetId, setBouquetId] = useState<string | undefined>(initialBouquet ?? lastBouquet[mode]);
	const [channels, setChannels] = useState<Channel[]>();
	// the list `channels` belongs to: another than bouquetId while that loads
	const [loadedId, setLoadedId] = useState<string>();
	const loading = loadedId !== bouquetId || !channels;
	const [error, setError] = useState<Error>();
	const [index, setIndex] = useState(0);
	const [filter, setFilter] = useState('');
	const [searching, setSearching] = useState(false);
	const [editing, setEditing] = useState(false);
	const [moving, setMoving] = useState<string | null>(null);
	const [removing, setRemoving] = useState<Channel | null>(null);
	const [epg, setEpg] = useState<Record<string, NowNext>>({});
	const [railFocus, setRailFocus] = useState(false);
	const [group, setGroup] = useState<BouquetGroup>('favorites');
	const digits = useRef<{ text: string; timer?: number }>({ text: '' });

	useEffect(() => {
		api.bouquets(mode).then(
			(all) => {
				const l = offered(all);
				setBouquets(l);
				setBouquetId((id) => {
					const keep = id ? l.find((b) => b.id === id) : undefined;
					// the rail shows the group of the list it opens with
					if (keep) setGroup(groupOf(keep));
					else if (id?.startsWith('src-')) setGroup('provider');
					return keep || id?.startsWith('src-') ? id : firstOf(l, 'favorites');
				});
			},
			setError,
		);
	}, [api, mode]);

	// only the answer to the newest request counts
	const request = useRef(0);
	const loadChannels = (id: string, keepIndex = false) => {
		const n = ++request.current;
		api.channels(id).then(
			(l) => {
				if (n !== request.current) return;
				setChannels(l);
				setLoadedId(id);
				setError(undefined);
				if (!keepIndex) {
					const was = lastChannel[id] ? l.findIndex((c) => c.id === lastChannel[id]) : -1;
					const cur = current?.channel ? l.findIndex((c) => c.id === current.channel!.id) : -1;
					setIndex(was >= 0 ? was : cur >= 0 ? cur : 0);
				}
			},
			(e) => n === request.current && setError(e),
		);
	};

	// The rows of the list before stay (dimmed) until the new ones are there:
	// taken away, they took the focus with them, and the keys pressed until
	// the next list was loaded went nowhere. Stepped through quickly, only
	// the list it rests on is loaded.
	const picked = useRef(0);

	useEffect(() => {
		if (!bouquetId) return;
		lastBouquet[mode] = bouquetId;
		const b = bouquets?.find((x) => x.id === bouquetId);
		if (b) lastInGroup[mode + groupOf(b)] = bouquetId;
		setError(undefined);
		setFilter('');
		setEditing(false);
		setMoving(null);
		request.current++;
		const quick = performance.now() - picked.current < 400;
		picked.current = performance.now();
		const timer = window.setTimeout(() => loadChannels(bouquetId), quick ? 200 : 0);
		return () => window.clearTimeout(timer);
		// eslint-disable-next-line react-hooks/exhaustive-deps
	}, [api, bouquetId]);

	const shown = useMemo(() => {
		if (!channels) return undefined;
		if (!filter) return channels;
		const f = filter.toLowerCase();
		return channels.filter((c) => c.name.toLowerCase().includes(f));
	}, [channels, filter]);

	// now/next of the rows around the highlight — once the highlight rests
	// (a request per key costs more than it shows), and only when a module
	// answers it
	const hasEpg = app.has('epg');
	useEffect(() => {
		if (!hasEpg || loading || !shown?.length) return;
		const ids = shown.slice(Math.max(0, index - 12), index + 16).map((c) => c.id).filter((id) => !epg[id] || (epg[id].now && epg[id].now!.start + epg[id].now!.duration < ts));
		if (!ids.length) return;
		const timer = window.setTimeout(() => {
			api.nowNext(ids).then((l) => setEpg((e) => ({ ...e, ...Object.fromEntries(l.map((n) => [n.channelId, n])) })), () => undefined);
		}, 300);
		return () => window.clearTimeout(timer);
		// eslint-disable-next-line react-hooks/exhaustive-deps
	}, [shown, index, api, hasEpg, loading]);

	// stable, for the memoised rail. The focus moves over to the channels at
	// once, whether they are there yet or not — or with the list when an
	// error stands in its place
	const focusList = useRef(false);
	const pickBouquet = useCallback((id: string) => {
		setBouquetId(id);
		focusList.current = !focusById('clist');
	}, []);
	useEffect(() => {
		if (focusList.current && !error) focusList.current = !focusById('clist');
	}, [error, shown]);

	const bouquet = bouquets?.find((b) => b.id === bouquetId);
	const sel = loading ? undefined : shown?.[index];
	const selEpg = sel ? epg[sel.id] : undefined;

	const rail = useMemo(() => inGroup(bouquets, group), [bouquets, group]);

	// left / right in the channels: the list before / after in the rail
	// (round, as neutrino), the focus stays in the channels
	const stepBouquet = (d: number) => {
		if (!rail.length) return;
		const i = rail.findIndex((b) => b.id === bouquetId);
		const next = rail[(i + d + rail.length) % rail.length];
		if (next && next.id !== bouquetId) pickBouquet(next.id);
	};
	const hasProviders = useMemo(() => inGroup(bouquets, 'provider').length > 0, [bouquets]);
	const other: BouquetGroup = group === 'favorites' ? 'provider' : 'favorites';

	// yellow: the other group, with the list last shown there
	const switchGroup = () => {
		if (!bouquets) return;
		if (mode === 'iptv') return; // one group
		if (!hasProviders) return app.toast(t('Keine Anbieter-Listen – sie kommen mit dem Suchlauf (bouquets.xml)'));
		const last = lastInGroup[mode + other];
		setGroup(other);
		setBouquetId(last && bouquets.some((b) => b.id === last) ? last : firstOf(bouquets, other));
	};

	const jumpToNumber = (d: number) => {
		const st = digits.current;
		st.text = (st.text + d).slice(-4);
		window.clearTimeout(st.timer);
		const n = Number(st.text);
		const i = shown?.findIndex((c) => c.number === n) ?? -1;
		if (i >= 0) setIndex(i);
		st.timer = window.setTimeout(() => (st.text = ''), 1500);
	};

	const commitMove = async () => {
		if (!moving || !bouquetId) return;
		const id = moving;
		setMoving(null);
		try {
			await api.moveChannel(bouquetId, id, index);
			app.toast(t('Reihenfolge gespeichert'), 'ok');
		} catch (e: any) {
			app.toast(e.message, 'error');
			loadChannels(bouquetId);
		}
	};

	useActions((e) => {
		switch (e.action) {
			case 'back':
			case 'exit':
				if (moving) {
					setMoving(null);
					if (bouquetId) loadChannels(bouquetId, true);
					return true;
				}
				if (editing) return setEditing(false), true;
				if (filter) return setFilter(''), true;
				onClose();
				return true;
			case 'yellow':
				if (editing) return sel && setRemoving(sel), true;
				switchGroup();
				return true;
			case 'blue':
				if (!editing) setSearching(true);
				return true;
			case 'red':
				if (editable(bouquet)) {
					// a channel still carried along is put down (and saved) first
					if (moving) commitMove();
					setEditing((v) => !v);
				} else app.toast(t('Diese Liste ist automatisch sortiert – bearbeiten lassen sich Favoriten und eigene Listen.'));
				return true;
			case 'green':
				if (sel) app.toggleFavorite(sel);
				return true;
			case 'digit':
				jumpToNumber(e.digit!);
				return true;
			case 'pip':
				// the focused channel in the window (again: off)
				if (!app.has('pip')) return app.toast(t('Bild im Bild ist nicht verfügbar')), true;
				if (sel) app.togglePip(sel.id);
				return true;
			case 'radio':
				// the list of the other kind (TV ↔ radio), as on live TV
				if (!editing) onMode?.(mode === 'radio' ? 'tv' : 'radio');
				return true;
			case 'tv':
				// TV ↔ IPTV
				if (!app.has('iptv', 'waiputv')) return;
				if (!editing) onMode?.(mode === 'iptv' ? 'tv' : 'iptv');
				return true;
		}
	});

	return (
		<Layer priority={10} className="clist" help={moving ? 'clist/move' : editing ? 'clist/edit' : railFocus ? 'clist/rail' : 'clist'}>
			<div className={`clist__panel ${railFocus ? 'clist__panel--rail' : ''}`}>
				<BouquetRail key={group} title={mode === 'iptv' ? 'IPTV' : `${mode === 'radio' ? 'Radio · ' : ''}${t(GROUP_LABEL[group])}`} bouquets={bouquets && rail} bouquetId={bouquetId} onPick={pickBouquet} onFocusChange={setRailFocus} />

				<div className="clist__main">
					<div className="clist__head">
						<span className="clist__title clip">{bouquet ? bouquetName(bouquet) : t('Sender')}</span>
						{filter && (
							<Badge kind="accent">
								<Search /> {filter}
							</Badge>
						)}
						{editing && <Badge kind="warn">{moving ? t('Verschieben – OK setzt ab') : t('Bearbeiten')}</Badge>}
						<span className="clist__count num dim">{shown && !loading ? `${shown.length ? index + 1 : 0} / ${shown.length}` : ''}</span>
					</div>
					{error ? (
						<ErrorState error={error} onRetry={() => bouquetId && loadChannels(bouquetId)} />
					) : (
						<div className={`clist__list ${loading ? 'clist__list--loading' : ''}`}>
							<VirtualList
								id="clist"
								items={shown ?? []}
								index={index}
								rowHeight={4.25}
								autoFocus
								onIndex={(i) => {
									if (loading) return;
									if (moving && channels) {
										// carry the channel along while moving
										const from = channels.findIndex((c) => c.id === moving);
										const next = [...channels];
										const [c] = next.splice(from, 1);
										next.splice(i, 0, c);
										setChannels(next);
									}
									setIndex(i);
									if (!moving && bouquetId && shown?.[i]) lastChannel[bouquetId] = shown[i].id;
								}}
								onOk={(c) => {
									if (editing) {
										if (moving) commitMove();
										else setMoving(c.id);
										return;
									}
									// a channel picked: zap and close at once
									if (bouquetId) lastChannel[bouquetId] = c.id;
									if (current?.channel?.id !== c.id) app.zap(c, bouquetId);
									onClose();
								}}
								onAction={(e) => {
									if (editing || moving) return;
									if (e.action === 'left') return stepBouquet(-1), true;
									if (e.action === 'right') return stepBouquet(1), true;
									// rows of the list before, or none: nothing to move on or pick
									if ((loading || !shown?.length) && ['up', 'down', 'chUp', 'chDown', 'ok'].includes(e.action)) return true;
									// MENU: the lists
									if (e.action === 'menu') return focusById('clist-rail');
								}}
								renderRow={(c, _i, selected) => (
									<ChannelRow
										channel={c}
										now={epg[c.id]?.now}
										ts={ts}
										selected={selected}
										playing={current?.channel?.id === c.id}
										favorite={favorites.has(c.id)}
										editing={editing}
										moving={moving === c.id}
									/>
								)}
							/>
							{loading ? !shown && <div className="clist__none"><Spinner /></div> : !shown?.length && <div className="clist__none"><Empty title={filter ? t('Kein Sender gefunden') : t('Diese Liste ist leer')} text={filter ? t('Kein Sendername enthält „{filter}“.', { filter }) : bouquet?.kind === 'favorites' ? t('Mit der grünen Taste wird ein Sender zum Favoriten.') : undefined} /></div>}
						</div>
					)}
					<ColorKeys
						className="clist__keys"
						red={editable(bouquet) ? (editing ? t('Fertig') : t('Bearbeiten')) : undefined}
						green={sel && favorites.has(sel.id) ? t('Favorit entfernen') : t('Favorit')}
						yellow={editing ? (
							<>
								<Trash2 className="clist__key-icon" /> {t('Entfernen')}
							</>
						) : group === 'provider' || hasProviders ? t(GROUP_LABEL[other]) : undefined}
						blue={editing ? undefined : t('Suchen')}
					/>
				</div>
			</div>

			{sel && !railFocus && <ChannelPreview channel={sel} nowNext={selEpg} ts={ts} />}

			{searching && (
				<Keyboard
					title={t('Sender suchen')}
					value={filter}
					kind="text"
					onCancel={() => setSearching(false)}
					onDone={(v) => {
						setSearching(false);
						setFilter(v.trim());
						setIndex(0);
					}}
				/>
			)}
			{removing && bouquetId && (
				<Confirm
					title={t('{name} entfernen?', { name: removing.name })}
					text={t('Der Sender wird aus „{list}“ entfernt.', { list: bouquet ? bouquetName(bouquet) : '' })}
					confirm={t('Entfernen')}
					danger
					onCancel={() => setRemoving(null)}
					onConfirm={async () => {
						const ch = removing;
						setRemoving(null);
						try {
							await api.removeChannel(bouquetId, ch.id);
							loadChannels(bouquetId, true);
							app.toast(t('{name} entfernt', { name: ch.name }), 'ok');
						} catch (e: any) {
							app.toast(e.message, 'error');
						}
					}}
				/>
			)}
		</Layer>
	);
}

/* the lists on the left — 200 and more of them, so a virtual list like the
   channels: only the entries in view are in the DOM. It has its own
   highlight; leaving and coming back starts at the chosen list. */
const BouquetRail = memo(function BouquetRail({
	title,
	bouquets,
	bouquetId,
	onPick,
	onFocusChange,
}: {
	title: string;
	bouquets?: Bouquet[];
	bouquetId?: string;
	onPick: (id: string) => void;
	onFocusChange: (focused: boolean) => void;
}) {
	const chosen = Math.max(0, bouquets?.findIndex((b) => b.id === bouquetId) ?? 0);
	const [index, setIndex] = useState(chosen);
	const [focused, setFocused] = useState(false);
	// unfocused, the rail shows the chosen list
	const shown = focused ? index : chosen;
	return (
		<Group id="clist-rail-box" className="clist__rail">
			<span className="eyebrow clist__rail-title">{title}</span>
			{bouquets && (
				<VirtualList
					id="clist-rail"
					items={bouquets}
					index={shown}
					onIndex={setIndex}
					rowHeight={3.625}
					onFocusChange={(f) => {
						if (f) setIndex(chosen);
						setFocused(f);
						onFocusChange(f);
					}}
					onOk={(b) => onPick(b.id)}
					onAction={(e, b) => {
						if (e.action === 'right' && b) {
							onPick(b.id);
							return true;
						}
						// MENU again: back to the channels
						if (e.action === 'menu') return focusById('clist');
					}}
					renderRow={(b, _i, _sel, hot) => <RailEntry bouquet={b} on={b.id === bouquetId} hot={hot} />}
				/>
			)}
		</Group>
	);
});

const RailEntry = memo(function RailEntry({ bouquet: b, on, hot }: { bouquet: Bouquet; on: boolean; hot: boolean }) {
	const Icon = iconOf(b);
	return (
		<div className={`clist__bq ${on ? 'clist__bq--on' : ''} ${hot ? 'clist__bq--hot' : ''}`}>
			<Icon className="clist__bq-icon" strokeWidth={1.8} />
			<span className="clist__bq-name clip">{bouquetName(b)}</span>
			<span className="clist__bq-count num">{b.count}</span>
		</div>
	);
});

/* one row: rendered again only when what it shows changes */
const ChannelRow = memo(function ChannelRow({
	channel: c,
	now: n,
	ts,
	selected,
	playing,
	favorite,
	editing,
	moving,
}: {
	channel: Channel;
	now?: EpgEvent;
	ts: number;
	selected: boolean;
	playing: boolean;
	favorite: boolean;
	editing: boolean;
	moving: boolean;
}) {
	return (
		<div className={`crow ${selected ? 'crow--sel' : ''} ${playing ? 'crow--playing' : ''} ${moving ? 'crow--moving' : ''} ${c.gone ? 'crow--gone' : ''}`}>
			{editing ? <GripVertical className="crow__grip" /> : <span className="crow__num num">{c.number}</span>}
			<ChannelLogo channel={c} size="sm" />
			<span className="crow__text">
				<span className="crow__name clip">
					{c.name}
					{favorite && <Star className="crow__star" />}
					{c.encrypted && <Lock className="crow__lock" />}
				</span>
				<span className="crow__now clip">{c.gone ? t('nicht mehr gefunden') : n ? n.title : c.group ?? ''}</span>
			</span>
			{n && <Progress className="crow__progress" value={progress(n.start, n.duration, ts)} />}
			{playing && <span className="crow__live" />}
		</div>
	);
});

/* the highlighted channel's programme; it changes in place (no remount, so
   no entry animation on every key) */
const ChannelPreview = memo(function ChannelPreview({ channel: sel, nowNext: selEpg, ts }: { channel: Channel; nowNext?: NowNext; ts: number }) {
	return (
		<div className="clist__preview">
			<div className="clist__preview-head">
				<ChannelLogo channel={sel} size="lg" />
				<div>
					<div className="clist__preview-name">{sel.name}</div>
					<div className="dim">
						{sel.number} · {sel.source === 'iptv' ? `IPTV${sel.group ? ` · ${sel.group}` : ''}` : sel.position ?? (sel.source === 'cable' ? t('Kabel') : 'DVB-T2')}
					</div>
				</div>
			</div>
			{selEpg?.now ? (
				<>
					<div className="clist__preview-now">
						<span className="eyebrow">
							{t('Jetzt')} · {hhmm(selEpg.now.start)} – {hhmm(selEpg.now.start + selEpg.now.duration)}
						</span>
						<div className="clist__preview-title">{selEpg.now.title}</div>
						<Progress value={progress(selEpg.now.start, selEpg.now.duration, ts)} />
						<p className="clip-3 muted">{selEpg.now.description}</p>
					</div>
					{selEpg.next && (
						<div className="clist__preview-next">
							<span className="eyebrow">{t('Danach')} · {hhmm(selEpg.next.start)}</span>
							<div className="clip">{selEpg.next.title}</div>
							<span className="dim">{minutes(selEpg.next.duration)}</span>
						</div>
					)}
				</>
			) : (
				<p className="dim">{t('Keine Programminformationen')}</p>
			)}
		</div>
	);
});
