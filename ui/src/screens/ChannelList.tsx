/* Channel list overlay over live TV: lists on the left, channels in the
 * middle, the highlighted channel's programme on the right. */
import { memo, useCallback, useEffect, useMemo, useRef, useState } from 'react';
import { Cable, Globe, GripVertical, Heart, LayoutList, ListOrdered, Lock, Radio as RadioIcon, Satellite, Search, Star, TowerControl, Trash2 } from 'lucide-react';
import type { LucideIcon } from 'lucide-react';
import type { Bouquet, Channel, EpgEvent, NowNext } from '../api/types';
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
import './ChannelList.css';

const ICONS: Record<string, LucideIcon> = {
	favorites: Heart,
	all: LayoutList,
	sat: Satellite,
	cable: Cable,
	terrestrial: TowerControl,
	iptv: Globe,
	user: ListOrdered,
};

function iconOf(b: Bouquet): LucideIcon {
	if (b.radio) return RadioIcon;
	if (b.kind === 'provider' || b.kind === 'iptv') return ICONS[b.source ?? 'sat'] ?? LayoutList;
	return ICONS[b.kind] ?? LayoutList;
}

const editable = (b?: Bouquet) => !!b && (b.kind === 'favorites' || b.kind === 'user');

let lastBouquet: Record<string, string> = {};

export function ChannelList({ radio, initialBouquet, onClose }: { radio: boolean; initialBouquet?: string; onClose: () => void }) {
	const app = useApp();
	const { api, current, favorites } = app;
	const t = useNow(30000) / 1000;
	const [bouquets, setBouquets] = useState<Bouquet[]>();
	const [bouquetId, setBouquetId] = useState<string | undefined>(initialBouquet ?? lastBouquet[radio ? 'r' : 't']);
	const [channels, setChannels] = useState<Channel[]>();
	const [error, setError] = useState<Error>();
	const [index, setIndex] = useState(0);
	const [filter, setFilter] = useState('');
	const [searching, setSearching] = useState(false);
	const [editing, setEditing] = useState(false);
	const [moving, setMoving] = useState<string | null>(null);
	const [removing, setRemoving] = useState<Channel | null>(null);
	const [epg, setEpg] = useState<Record<string, NowNext>>({});
	const [railFocus, setRailFocus] = useState(false);
	const digits = useRef<{ text: string; timer?: number }>({ text: '' });

	useEffect(() => {
		api.bouquets(radio).then(
			(l) => {
				setBouquets(l);
				setBouquetId((id) => (id && l.some((b) => b.id === id) ? id : (l.find((b) => b.kind === 'favorites' && b.count > 0) ?? l.find((b) => b.kind === 'all') ?? l[0])?.id));
			},
			setError,
		);
	}, [api, radio]);

	const loadChannels = (id: string, keepIndex = false) => {
		api.channels(id).then(
			(l) => {
				setChannels(l);
				setError(undefined);
				if (!keepIndex) {
					const cur = current?.channel ? l.findIndex((c) => c.id === current.channel!.id) : -1;
					setIndex(cur >= 0 ? cur : 0);
				}
			},
			setError,
		);
	};

	useEffect(() => {
		if (!bouquetId) return;
		lastBouquet[radio ? 'r' : 't'] = bouquetId;
		setChannels(undefined);
		setFilter('');
		setEditing(false);
		setMoving(null);
		loadChannels(bouquetId);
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
		if (!hasEpg || !shown?.length) return;
		const ids = shown.slice(Math.max(0, index - 12), index + 16).map((c) => c.id).filter((id) => !epg[id] || (epg[id].now && epg[id].now!.start + epg[id].now!.duration < t));
		if (!ids.length) return;
		const timer = window.setTimeout(() => {
			api.nowNext(ids).then((l) => setEpg((e) => ({ ...e, ...Object.fromEntries(l.map((n) => [n.channelId, n])) })), () => undefined);
		}, 300);
		return () => window.clearTimeout(timer);
		// eslint-disable-next-line react-hooks/exhaustive-deps
	}, [shown, index, api, hasEpg]);

	// stable, for the memoised rail. The channels of the picked list come
	// later (and an empty list has none): the focus moves over once the
	// list is on screen, not at once — while it loads there is no list to
	// take it, and it stayed in the rail, where OK picks a list, not a channel
	const focusList = useRef(false);
	const bouquetRef = useRef(bouquetId);
	bouquetRef.current = bouquetId;
	const pickBouquet = useCallback((id: string) => {
		// the list already shown: nothing loads, move over now
		if (id === bouquetRef.current && focusById('clist')) return;
		focusList.current = true;
		setBouquetId(id);
	}, []);
	useEffect(() => {
		if (focusList.current && shown?.length) {
			focusList.current = false;
			focusById('clist');
		}
	}, [shown]);

	const bouquet = bouquets?.find((b) => b.id === bouquetId);
	const sel = shown?.[index];
	const selEpg = sel ? epg[sel.id] : undefined;

	const cycleSource = () => {
		if (!bouquets) return;
		const srcs = bouquets.filter((b) => b.kind === 'provider' || b.kind === 'iptv');
		if (!srcs.length) return;
		const i = srcs.findIndex((b) => b.id === bouquetId);
		setBouquetId(srcs[(i + 1) % srcs.length].id);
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
			app.toast('Reihenfolge gespeichert', 'ok');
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
				cycleSource();
				return true;
			case 'blue':
				if (!editing) setSearching(true);
				return true;
			case 'red':
				if (editable(bouquet)) {
					setEditing((v) => !v);
					setMoving(null);
				} else app.toast('Diese Liste ist automatisch sortiert – bearbeiten lassen sich Favoriten und eigene Listen.');
				return true;
			case 'green':
				if (sel) app.toggleFavorite(sel);
				return true;
			case 'digit':
				jumpToNumber(e.digit!);
				return true;
			case 'pip':
				// the focused channel in the window (again: off)
				if (!app.has('pip')) return app.toast('Bild im Bild ist nicht verfügbar'), true;
				if (sel) app.togglePip(sel.id);
				return true;
			case 'radio':
				return false;
		}
	});

	return (
		<Layer priority={10} className="clist">
			<div className={`clist__panel ${railFocus ? 'clist__panel--rail' : ''}`}>
				<BouquetRail radio={radio} bouquets={bouquets} bouquetId={bouquetId} onPick={pickBouquet} onFocusChange={setRailFocus} />

				<div className="clist__main">
					<div className="clist__head">
						<span className="clist__title clip">{bouquet?.name ?? 'Sender'}</span>
						{filter && (
							<Badge kind="accent">
								<Search /> {filter}
							</Badge>
						)}
						{editing && <Badge kind="warn">{moving ? 'Verschieben – OK setzt ab' : 'Bearbeiten'}</Badge>}
						<span className="clist__count num dim">{shown ? `${shown.length ? index + 1 : 0} / ${shown.length}` : ''}</span>
					</div>
					{error ? (
						<ErrorState error={error} onRetry={() => bouquetId && loadChannels(bouquetId)} />
					) : !shown ? (
						<Spinner />
					) : !shown.length ? (
						<Empty title={filter ? 'Kein Sender gefunden' : 'Diese Liste ist leer'} text={filter ? `Kein Sendername enthält „${filter}“.` : bouquet?.kind === 'favorites' ? 'Mit der grünen Taste wird ein Sender zum Favoriten.' : undefined} />
					) : (
						<VirtualList
							id="clist"
							items={shown}
							index={index}
							rowHeight={4.25}
							autoFocus
							onIndex={(i) => {
								if (moving && channels) {
									// carry the channel along while moving
									const from = channels.findIndex((c) => c.id === moving);
									const next = [...channels];
									const [c] = next.splice(from, 1);
									next.splice(i, 0, c);
									setChannels(next);
								}
								setIndex(i);
							}}
							onOk={(c) => {
								if (editing) {
									if (moving) commitMove();
									else setMoving(c.id);
									return;
								}
								if (current?.channel?.id === c.id) onClose();
								else app.zap(c);
							}}
							onAction={(e) => {
								if (e.action === 'left') return focusById('clist-rail');
							}}
							renderRow={(c, _i, selected) => (
								<ChannelRow
									channel={c}
									now={epg[c.id]?.now}
									t={t}
									selected={selected}
									playing={current?.channel?.id === c.id}
									favorite={favorites.has(c.id)}
									editing={editing}
									moving={moving === c.id}
								/>
							)}
						/>
					)}
					<ColorKeys
						className="clist__keys"
						red={editable(bouquet) ? (editing ? 'Fertig' : 'Bearbeiten') : undefined}
						green={sel && favorites.has(sel.id) ? 'Favorit entfernen' : 'Favorit'}
						yellow={editing ? (
							<>
								<Trash2 className="clist__key-icon" /> Entfernen
							</>
						) : 'Quelle'}
						blue={editing ? undefined : 'Suchen'}
					/>
				</div>
			</div>

			{sel && !railFocus && <ChannelPreview channel={sel} nowNext={selEpg} t={t} />}

			{searching && (
				<Keyboard
					title="Sender suchen"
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
					title={`${removing.name} entfernen?`}
					text={`Der Sender wird aus „${bouquet?.name}“ entfernt.`}
					confirm="Entfernen"
					danger
					onCancel={() => setRemoving(null)}
					onConfirm={async () => {
						const ch = removing;
						setRemoving(null);
						try {
							await api.removeChannel(bouquetId, ch.id);
							loadChannels(bouquetId, true);
							app.toast(`${ch.name} entfernt`, 'ok');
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
	radio,
	bouquets,
	bouquetId,
	onPick,
	onFocusChange,
}: {
	radio: boolean;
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
			<span className="eyebrow clist__rail-title">{radio ? 'Radio' : 'Listen'}</span>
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
			<span className="clist__bq-name clip">{b.name}</span>
			<span className="clist__bq-count num">{b.count}</span>
		</div>
	);
});

/* one row: rendered again only when what it shows changes */
const ChannelRow = memo(function ChannelRow({
	channel: c,
	now: n,
	t,
	selected,
	playing,
	favorite,
	editing,
	moving,
}: {
	channel: Channel;
	now?: EpgEvent;
	t: number;
	selected: boolean;
	playing: boolean;
	favorite: boolean;
	editing: boolean;
	moving: boolean;
}) {
	return (
		<div className={`crow ${selected ? 'crow--sel' : ''} ${playing ? 'crow--playing' : ''} ${moving ? 'crow--moving' : ''}`}>
			{editing ? <GripVertical className="crow__grip" /> : <span className="crow__num num">{c.number}</span>}
			<ChannelLogo channel={c} size="sm" />
			<span className="crow__text">
				<span className="crow__name clip">
					{c.name}
					{favorite && <Star className="crow__star" />}
					{c.encrypted && <Lock className="crow__lock" />}
				</span>
				<span className="crow__now clip">{n ? n.title : c.group ?? ''}</span>
			</span>
			{n && <Progress className="crow__progress" value={progress(n.start, n.duration, t)} />}
			{playing && <span className="crow__live" />}
		</div>
	);
});

/* the highlighted channel's programme; it changes in place (no remount, so
   no entry animation on every key) */
const ChannelPreview = memo(function ChannelPreview({ channel: sel, nowNext: selEpg, t }: { channel: Channel; nowNext?: NowNext; t: number }) {
	return (
		<div className="clist__preview">
			<div className="clist__preview-head">
				<ChannelLogo channel={sel} size="lg" />
				<div>
					<div className="clist__preview-name">{sel.name}</div>
					<div className="dim">
						{sel.number} · {sel.source === 'iptv' ? `IPTV${sel.group ? ` · ${sel.group}` : ''}` : sel.position ?? (sel.source === 'cable' ? 'Kabel' : 'DVB-T2')}
					</div>
				</div>
			</div>
			{selEpg?.now ? (
				<>
					<div className="clist__preview-now">
						<span className="eyebrow">
							Jetzt · {hhmm(selEpg.now.start)} – {hhmm(selEpg.now.start + selEpg.now.duration)}
						</span>
						<div className="clist__preview-title">{selEpg.now.title}</div>
						<Progress value={progress(selEpg.now.start, selEpg.now.duration, t)} />
						<p className="clip-3 muted">{selEpg.now.description}</p>
					</div>
					{selEpg.next && (
						<div className="clist__preview-next">
							<span className="eyebrow">Danach · {hhmm(selEpg.next.start)}</span>
							<div className="clip">{selEpg.next.title}</div>
							<span className="dim">{minutes(selEpg.next.duration)}</span>
						</div>
					)}
				</>
			) : (
				<p className="dim">Keine Programminformationen</p>
			)}
		</div>
	);
});
