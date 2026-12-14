/* Favourites: the channels the user picked, as a grid with what runs now.
 * OK zaps, red removes, yellow moves (left/right/up/down, OK or yellow
 * again ends), green adds channels from the full list. */
import { useEffect, useMemo, useState } from 'react';
import { Check, Heart, Move, Plus } from 'lucide-react';
import type { Channel, NowNext } from '../api/types';
import { useApp } from '../lib/store';
import { useActions } from '../nav/NavProvider';
import { focusById } from '../nav/spatial';
import { Group, Layer, Nav } from '../components/Nav';
import { PageHeader } from '../components/PageHeader';
import { ChannelLogo, ColorKeys, Empty, ErrorState, Progress, Spinner } from '../components/display';
import { Dialog } from '../components/Dialog';
import { Button } from '../components/controls';
import { VirtualList } from '../components/VirtualList';
import { useAsync, useNow } from '../lib/hooks';
import { hhmm, progress } from '../lib/format';
import { t } from '../lib/i18n';
import './Favorites.css';

const COLS = 5;

export function Favorites() {
	const app = useApp();
	const { api } = app;
	const list = useAsync(() => api.channels('fav'), [api]);
	const [order, setOrder] = useState<Channel[] | null>(null);
	const [moving, setMoving] = useState<string | null>(null);
	const [adding, setAdding] = useState(false);
	const [nowNext, setNowNext] = useState<Map<string, NowNext>>(new Map());
	const now = useNow(30_000);

	useEffect(() => {
		if (list.data) setOrder(list.data);
	}, [list.data]);

	const ids = useMemo(() => (order ?? []).map((c) => c.id).join(','), [order]);
	useEffect(() => {
		if (!ids) return;
		let alive = true;
		api.nowNext(ids.split(',')).then(
			(l) => alive && setNowNext(new Map(l.map((n) => [n.channelId, n]))),
			() => undefined,
		);
		return () => {
			alive = false;
		};
	}, [api, ids, Math.floor(now / 300_000)]);

	const save = async (next: Channel[], msg?: string) => {
		const prev = order;
		setOrder(next);
		try {
			await api.setFavorites(next.map((c) => c.id));
			app.syncFavorites(next.map((c) => c.id));
			if (msg) app.toast(msg, 'ok');
		} catch (e: any) {
			setOrder(prev);
			app.toast(t('Favoriten nicht gespeichert: {msg}', { msg: e.message }), 'error');
		}
	};

	const shift = (id: string, d: number) => {
		if (!order) return;
		const i = order.findIndex((c) => c.id === id);
		const j = i + d;
		if (i < 0 || j < 0 || j >= order.length) return;
		const next = [...order];
		next.splice(i, 1);
		next.splice(j, 0, order[i]);
		setOrder(next);
		requestAnimationFrame(() => focusById(`fav-${id}`));
	};

	const endMove = () => {
		if (!moving || !order) return;
		setMoving(null);
		save(order, t('Reihenfolge gespeichert'));
	};

	const remove = (ch: Channel) => {
		if (!order) return;
		const i = order.findIndex((c) => c.id === ch.id);
		const next = order.filter((c) => c.id !== ch.id);
		save(next, t('{name} entfernt', { name: ch.name }));
		const n = next[Math.min(i, next.length - 1)];
		if (n) requestAnimationFrame(() => focusById(`fav-${n.id}`));
	};

	useActions((e) => {
		if (adding) return;
		if (e.action === 'back') {
			if (moving) endMove();
			else app.back();
			return true;
		}
		// holding EXIT goes to TV (the shell): a card being moved is put down
		// and the order saved first
		if (e.action === 'exit' && moving) endMove();
		if (e.action === 'green' && !moving) {
			setAdding(true);
			return true;
		}
	});

	return (
		<Layer priority={5} className="page favs" help={moving ? 'favorites/move' : 'favorites'}>
			<PageHeader icon={Heart} title={t('Favoriten')} extra={order && <span className="dim num">{order.length === 1 ? t('1 Sender') : t('{n} Sender', { n: order.length })}</span>} />

			{list.error ? (
				<ErrorState error={list.error} onRetry={list.reload} />
			) : !order ? (
				<Spinner />
			) : !order.length ? (
				<Empty icon={Heart} title={t('Noch keine Favoriten')} text={t('Mit der grünen Taste Sender hinzufügen — oder in der Senderliste mit Grün markieren.')}>
					<Button id="fav-add-empty" icon={Plus} variant="primary" autoFocus onOk={() => setAdding(true)}>
						{t('Sender hinzufügen')}
					</Button>
				</Empty>
			) : (
				<Group id="fav-grid" className="favs__grid" scroll>
					{order.map((ch, i) => {
						const nn = nowNext.get(ch.id);
						const ev = nn?.now;
						const isMoving = moving === ch.id;
						return (
							<Nav
								key={ch.id}
								id={`fav-${ch.id}`}
								className={`favcard ${isMoving ? 'favcard--moving' : ''} ${moving && !isMoving ? 'favcard--dim' : ''}`}
								autoFocus={i === 0}
								onOk={() => {
									if (moving) return endMove();
									app.zap(ch).then(() => app.toTv());
								}}
								onAction={(e) => {
									if (isMoving) {
										const d = e.action === 'left' ? -1 : e.action === 'right' ? 1 : e.action === 'up' ? -COLS : e.action === 'down' ? COLS : 0;
										if (d) return shift(ch.id, d), true;
										if (e.action === 'yellow') return endMove(), true;
										return;
									}
									if (moving) return;
									if (e.action === 'red') return remove(ch), true;
									if (e.action === 'yellow') return setMoving(ch.id), true;
								}}
							>
								<span className="favcard__num num">{i + 1}</span>
								{isMoving && <Move className="favcard__move" />}
								<ChannelLogo channel={ch} size="lg" />
								<span className="favcard__name clip">{ch.name}</span>
								<span className="favcard__now clip">{ev ? ev.title : <span className="dim">{t('Keine Programmdaten')}</span>}</span>
								{ev && (
									<span className="favcard__time num dim">
										{hhmm(ev.start)} – {hhmm(ev.start + ev.duration)}
									</span>
								)}
								{ev && <Progress value={progress(ev.start, ev.duration, now / 1000)} />}
							</Nav>
						);
					})}
				</Group>
			)}

			<ColorKeys
				className="favs__keys"
				red={moving ? undefined : t('Entfernen')}
				green={moving ? undefined : t('Hinzufügen')}
				yellow={moving ? t('Fertig') : t('Verschieben')}
				blue={undefined}
			/>

			{adding && (
				<AddChannels
					have={new Set((order ?? []).map((c) => c.id))}
					onClose={() => setAdding(false)}
					onAdd={(chs) => {
						setAdding(false);
						if (chs.length) save([...(order ?? []), ...chs], chs.length === 1 ? t('{name} hinzugefügt', { name: chs[0].name }) : t('{n} Sender hinzugefügt', { n: chs.length }));
					}}
				/>
			)}
		</Layer>
	);
}

/* the full TV list with checkmarks; OK toggles, green takes them */
function AddChannels({ have, onAdd, onClose }: { have: Set<string>; onAdd: (c: Channel[]) => void; onClose: () => void }) {
	const { api } = useApp();
	// TV and the IPTV channels
	const all = useAsync(() => Promise.all([api.channels('all-tv'), api.channels('all-iptv').catch(() => [] as Channel[])]).then(([tv, iptv]) => [...tv, ...iptv]), [api]);
	const [picked, setPicked] = useState<Channel[]>([]);
	const [index, setIndex] = useState(0);
	const items = useMemo(() => (all.data ?? []).filter((c) => !have.has(c.id)), [all.data, have]);
	const isPicked = (c: Channel) => picked.some((p) => p.id === c.id);

	return (
		<Dialog
			title={t('Sender hinzufügen')}
			help="favorites/add"
			onClose={onClose}
			footer={
				<>
					<Button id="add-cancel" variant="ghost" onOk={onClose}>
						{t('Abbrechen')}
					</Button>
					<Button id="add-ok" icon={Check} variant="primary" disabled={!picked.length} onOk={() => onAdd(picked)}>
						{picked.length ? t('{n} hinzufügen', { n: picked.length }) : t('Hinzufügen')}
					</Button>
				</>
			}
		>
			{all.error ? (
				<ErrorState error={all.error} onRetry={all.reload} />
			) : !all.data ? (
				<Spinner />
			) : (
				<div className="favadd">
					<VirtualList
						id="favadd"
						items={items}
						index={Math.min(index, Math.max(0, items.length - 1))}
						onIndex={setIndex}
						rowHeight={3.75}
						autoFocus
						onOk={(c) => setPicked((p) => (isPicked(c) ? p.filter((x) => x.id !== c.id) : [...p, c]))}
						onAction={(e) => {
							if (e.action === 'green' && picked.length) return onAdd(picked), true;
						}}
						renderRow={(c, _i, sel) => (
							<div className={`favadd__row ${sel ? 'favadd__row--sel' : ''}`}>
								<span className={`favadd__check ${isPicked(c) ? 'favadd__check--on' : ''}`}>{isPicked(c) && <Check />}</span>
								<span className="num dim favadd__nr">{c.number}</span>
								<ChannelLogo channel={c} size="sm" />
								<span className="clip">{c.name}</span>
							</div>
						)}
					/>
					<ColorKeys green={t('Übernehmen')} />
				</div>
			)}
		</Dialog>
	);
}
