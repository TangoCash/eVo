/* Senderverwaltung in the web interface: the TV section
 * (screens/settings/Channels.tsx) — the lists, renaming the user's own —
 * and in place of its links to the favourites screen and the channel
 * list's edit mode: the favourites (add, order, remove) and the channels
 * of the user's lists (order, remove) right here. */
import { useMemo, useRef, useState } from 'react';
import { GripVertical } from 'lucide-react';
import type { Bouquet, Channel } from '../../api/types';
import { bouquetName, inGroup } from '../../lib/bouquets';
import { t } from '../../lib/i18n';
import { Card, Field, Loading, Modal, TextField, useLoad, type SP } from './common';

const KIND: Record<Bouquet['kind'], string> = { favorites: 'Favoriten', user: 'Favoritenliste (ubouquets.xml)', provider: 'Anbieter-Liste', iptv: 'IPTV', all: 'Alle Sender' };

const count = (n: number) => (n === 1 ? t('1 Sender') : t('{n} Sender', { n }));

export function ChannelsSection(p: SP) {
	const { api } = p;
	const tv = useLoad(() => api.bouquets(false), [api]);
	const radio = useLoad(() => api.bouquets(true), [api]);
	const iptv = useLoad(() => api.bouquets('iptv'), [api]);
	const [open, setOpen] = useState<Bouquet | null>(null);

	const rename = (b: Bouquet, name: string) => {
		const n = name.trim();
		if (!n || n === b.name) return;
		api.renameBouquet(b.id, n).then(() => {
			tv.set((tv.data ?? []).map((x) => (x.id === b.id ? { ...x, name: n } : x)));
			p.notify(t('Liste heißt jetzt „{name}“', { name: n }));
		}, p.fail);
	};
	const all = tv.data?.find((b) => b.kind === 'all');

	// the user's lists by drag and drop (mouse or finger on the handle):
	// reordered while dragged, saved when let go (PUT /bouquets/order)
	const [drag, setDrag] = useState<string | null>(null);
	const before = useRef<Bouquet[] | null>(null);
	const dragTo = (x: number, y: number) => {
		const over = (document.elementFromPoint(x, y) as HTMLElement | null)?.closest<HTMLElement>('[data-bq]')?.dataset.bq;
		const l = tv.data;
		if (!drag || !l || !over || over === drag) return;
		const own = l.filter((b) => b.kind === 'user');
		const from = own.findIndex((b) => b.id === drag);
		const to = own.findIndex((b) => b.id === over);
		if (from < 0 || to < 0) return;
		const next = [...own];
		next.splice(from, 1);
		next.splice(to, 0, own[from]);
		let k = 0;
		tv.set(l.map((b) => (b.kind === 'user' ? next[k++] : b)));
	};
	const drop = () => {
		const l = tv.data;
		setDrag(null);
		if (!l || !before.current) return;
		const ids = l.filter((b) => b.kind === 'user').map((b) => b.id);
		const was = before.current.filter((b) => b.kind === 'user').map((b) => b.id);
		const prev = before.current;
		before.current = null;
		if (ids.join() === was.join()) return;
		api.setBouquetOrder(ids).then(
			() => p.notify(t('Reihenfolge gespeichert')),
			(e) => {
				tv.set(prev);
				p.fail(e);
			},
		);
	};

	return (
		<>
			<FavoritesCard p={p} allId={all?.id} onChanged={tv.reload} />

			<Card title={t('TV-Listen')} note={tv.data ? t('Eigene Listen am Griff ⠿ in die gewünschte Reihenfolge ziehen. Dazu {n} Anbieter-Listen aus dem Suchlauf (bouquets.xml) – in der Senderliste mit Gelb; sie lassen sich nicht umbenennen. Die Listen der IPTV-Playlists stehen unten.', { n: inGroup(tv.data, 'provider').length }) : undefined}>
				{!tv.data ? (
					<Loading data={tv.data} />
				) : (
					inGroup(tv.data, 'favorites').map((b) =>
						b.kind === 'user' ? (
							<div key={b.id} data-bq={b.id} className={'wi-bq' + (drag === b.id ? ' dragging' : '')}>
								<span
									className="wi-bq__grip"
									title={t('Ziehen zum Verschieben')}
									onPointerDown={(e) => {
										e.preventDefault();
										e.currentTarget.setPointerCapture(e.pointerId);
										before.current = tv.data ?? null;
										setDrag(b.id);
									}}
									onPointerMove={(e) => drag && dragTo(e.clientX, e.clientY)}
									onPointerUp={drop}
									onPointerCancel={drop}
								>
									<GripVertical size={18} />
								</span>
								<TextField label={<small className="dim">{`${t(KIND[b.kind])} · ${count(b.count)}`}</small>} value={b.name} onChange={(v) => rename(b, v)} width="220px" />
								<div className="wi-row" style={{ justifyContent: 'flex-end', marginTop: -4, marginBottom: 6 }}>
									<button className="small" onClick={() => setOpen(b)}>
										{t('Sender bearbeiten')}
									</button>
								</div>
							</div>
						) : (
							<Field key={b.id} label={bouquetName(b)} hint={`${t(KIND[b.kind])} · ${count(b.count)}`}>
								<span className="dim">🔒</span>
							</Field>
						),
					)
				)}
			</Card>

			<Card title={t('Radio-Listen')}>
				{!radio.data ? (
					<Loading data={radio.data} />
				) : (
					inGroup(radio.data, 'favorites').map((b) => (
						<Field key={b.id} label={bouquetName(b)} hint={`${t(KIND[b.kind])} · ${count(b.count)}`}>
							<span />
						</Field>
					))
				)}
			</Card>

			<Card title={t('IPTV-Listen')} note={t('Eine Liste je Gruppe der Playlists; Playlists hinzufügen, neu laden und löschen unter Empfang.')}>
				{!iptv.data ? (
					<Loading data={iptv.data} />
				) : iptv.data.length === 0 ? (
					<p className="dim">{t('Keine IPTV-Playlists')}</p>
				) : (
					iptv.data.map((b) => (
						<Field key={b.id} label={bouquetName(b)} hint={`${t(KIND[b.kind])} · ${count(b.count)}`}>
							<span />
						</Field>
					))
				)}
			</Card>

			{open && (
				<ListModal
					p={p}
					bouquet={open}
					onClose={() => {
						setOpen(null);
						tv.reload();
					}}
				/>
			)}
		</>
	);
}

/* the favourites: order, remove, add from all channels (PUT /favorites) */
function FavoritesCard({ p, allId, onChanged }: { p: SP; allId?: string; onChanged: () => void }) {
	const { api } = p;
	const favs = useLoad(() => api.channels('fav'), [api]);
	const [allChans, setAllChans] = useState<Channel[] | null>(null);
	const [query, setQuery] = useState('');
	const list = favs.data ?? [];

	const save = (next: Channel[], done?: string) => {
		const before = favs.data;
		favs.set(next);
		api.setFavorites(next.map((c) => c.id)).then(
			() => {
				if (done) p.notify(done);
				onChanged();
			},
			(e) => {
				favs.set(before);
				p.fail(e);
			},
		);
	};
	const move = (i: number, d: number) => {
		const j = i + d;
		if (j < 0 || j >= list.length) return;
		const next = [...list];
		[next[i], next[j]] = [next[j], next[i]];
		save(next);
	};
	const loadAll = () => {
		if (allChans || !allId) return;
		api.channels(allId).then(setAllChans, p.fail);
	};
	const hits = useMemo(() => {
		const q = query.trim().toLowerCase();
		if (!q || !allChans) return [];
		const have = new Set(list.map((c) => c.id));
		return allChans.filter((c) => !have.has(c.id) && c.name.toLowerCase().includes(q)).slice(0, 12);
	}, [query, allChans, list]);

	return (
		<Card title={t('Favoriten')} note={t('hinzufügen, entfernen, Reihenfolge')}>
			{!favs.data ? (
				<Loading data={favs.data} />
			) : (
				<ul className="wi-set-list">
					{list.map((c, i) => (
						<li key={c.id}>
							<span className="dim num">{i + 1}</span>
							<span className="grow">{c.name}</span>
							<button className="small" disabled={i === 0} onClick={() => move(i, -1)} title={t('Nach oben')}>
								↑
							</button>
							<button className="small" disabled={i === list.length - 1} onClick={() => move(i, 1)} title={t('Nach unten')}>
								↓
							</button>
							<button className="small danger" onClick={() => save(list.filter((x) => x.id !== c.id), t('„{name}“ aus den Favoriten entfernt', { name: c.name }))}>
								✕
							</button>
						</li>
					))}
					{!list.length && <li className="dim">{t('Noch keine Favoriten')}</li>}
				</ul>
			)}
			{allId && (
				<>
					<input className="wi-input" style={{ marginTop: 10 }} placeholder={t('Sender suchen und hinzufügen …')} value={query} onFocus={loadAll} onChange={(e) => setQuery(e.target.value)} />
					{hits.length > 0 && (
						<ul className="wi-set-list">
							{hits.map((c) => (
								<li key={c.id}>
									<span className="grow">{c.name}</span>
									<button
										className="small"
										onClick={() => {
											save([...list, c], t('„{name}“ zu den Favoriten', { name: c.name }));
											setQuery('');
										}}
									>
										+
									</button>
								</li>
							))}
						</ul>
					)}
				</>
			)}
		</Card>
	);
}

/* one of the user's lists: its channels in order, move and remove
 * (as the channel list's edit mode on the TV) */
function ListModal({ p, bouquet, onClose }: { p: SP; bouquet: Bouquet; onClose: () => void }) {
	const { api } = p;
	const chans = useLoad(() => api.channels(bouquet.id), [api, bouquet.id]);
	const list = chans.data ?? [];

	const move = (c: Channel, to: number) => {
		if (to < 0 || to >= list.length) return;
		const before = chans.data;
		const next = list.filter((x) => x.id !== c.id);
		next.splice(to, 0, c);
		chans.set(next);
		api.moveChannel(bouquet.id, c.id, to).catch((e) => {
			chans.set(before);
			p.fail(e);
		});
	};
	const remove = (c: Channel) => {
		if (!confirm(t('„{name}“ aus „{list}“ entfernen?', { name: c.name, list: bouquet.name }))) return;
		api.removeChannel(bouquet.id, c.id).then(() => {
			chans.set(list.filter((x) => x.id !== c.id));
			p.notify(t('„{name}“ entfernt', { name: c.name }));
		}, p.fail);
	};

	return (
		<Modal title={bouquet.name} onClose={onClose} footer={<button onClick={onClose}>{t('Fertig')}</button>}>
			{!chans.data ? (
				<Loading data={chans.data} />
			) : (
				<ul className="wi-set-list">
					{list.map((c, i) => (
						<li key={c.id}>
							<span className="dim num">{i + 1}</span>
							<span className="grow">{c.name}</span>
							<button className="small" disabled={i === 0} onClick={() => move(c, i - 1)} title={t('Nach oben')}>
								↑
							</button>
							<button className="small" disabled={i === list.length - 1} onClick={() => move(c, i + 1)} title={t('Nach unten')}>
								↓
							</button>
							<button className="small danger" onClick={() => remove(c)}>
								✕
							</button>
						</li>
					))}
					{!list.length && <li className="dim">{t('Keine Sender')}</li>}
				</ul>
			)}
		</Modal>
	);
}
