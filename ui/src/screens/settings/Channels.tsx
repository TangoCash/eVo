/* Senderverwaltung: the lists, which ones can be renamed and moved (yellow,
 * then up/down), where sorting channels happens (in the channel list
 * itself: red = edit mode). */
import { useState } from 'react';
import { FolderHeart, Heart, ListTree, Lock, Move, Radio, Tv } from 'lucide-react';
import type { Bouquet } from '../../api/types';
import { useApp } from '../../lib/store';
import { useAsync } from '../../lib/hooks';
import { Row, TextField } from '../../components/controls';
import { Group } from '../../components/Nav';
import { focusById } from '../../nav/spatial';
import { SGroup, SectionLoad } from './common';
import { bouquetName, inGroup } from '../../lib/bouquets';
import { t } from '../../lib/i18n';

const KIND: Record<Bouquet['kind'], string> = { favorites: 'Favoriten', user: 'Favoritenliste (ubouquets.xml)', provider: 'Anbieter-Liste', iptv: 'IPTV', all: 'Alle Sender' };

const count = (n: number) => (n === 1 ? t('1 Sender') : t('{n} Sender', { n }));

export function ChannelSettings() {
	const app = useApp();
	const tv = useAsync(() => app.api.bouquets(false), [app.api]);
	const radio = useAsync(() => app.api.bouquets(true), [app.api]);

	// yellow on one of the user's lists: up/down move it, OK / yellow / back
	// put it down and save the order (PUT /bouquets/order)
	const [moving, setMoving] = useState<string | null>(null);
	const shift = (id: string, d: number) => {
		const l = tv.data;
		if (!l) return;
		const own = l.filter((b) => b.kind === 'user');
		const i = own.findIndex((b) => b.id === id);
		const j = i + d;
		if (i < 0 || j < 0 || j >= own.length) return;
		const next = [...own];
		next.splice(i, 1);
		next.splice(j, 0, own[i]);
		let k = 0;
		tv.set(l.map((b) => (b.kind === 'user' ? next[k++] : b)));
		requestAnimationFrame(() => focusById(`bq-${id}`));
	};
	const endMove = async () => {
		const id = moving;
		setMoving(null);
		if (!id || !tv.data) return;
		requestAnimationFrame(() => focusById(`bq-${id}`));
		try {
			await app.api.setBouquetOrder(tv.data.filter((b) => b.kind === 'user').map((b) => b.id));
			app.toast(t('Reihenfolge gespeichert'), 'ok');
		} catch (e: any) {
			app.toast(e.message, 'error');
			tv.reload();
		}
	};

	const rename = async (b: Bouquet, name: string) => {
		if (!name.trim() || name === b.name) return;
		try {
			await app.api.renameBouquet(b.id, name.trim());
			tv.set((tv.data ?? []).map((x) => (x.id === b.id ? { ...x, name: name.trim() } : x)));
			app.toast(t('Liste heißt jetzt „{name}“', { name: name.trim() }), 'ok');
		} catch (e: any) {
			app.toast(e.message, 'error');
		}
	};

	return (
		<Group id="set-channels" className="sbody">
			<SGroup title={t('Favoriten')}>
				<Row id="go-favs" icon={Heart} label={t('Favoriten verwalten')} hint={t('hinzufügen, entfernen, Reihenfolge')} chevron autoFocus onOk={() => app.go({ name: 'favorites' })} />
				<Row id="go-list" icon={ListTree} label={t('Sender sortieren und löschen')} hint={t('in der Senderliste: OK im TV-Bild, dann Rot für den Bearbeiten-Modus')} chevron onOk={() => app.toTv()} />
			</SGroup>
			<SectionLoad state={tv}>
				{(list) => (
					<SGroup
						title={t('TV-Listen')}
						note={t('Dazu {n} Anbieter-Listen aus dem Suchlauf (bouquets.xml) – in der Senderliste mit Gelb; sie lassen sich nicht umbenennen. Die Listen der IPTV-Playlists stehen im IPTV-Modus (TV-Taste).', { n: inGroup(list, 'provider').length })}
					>
						{inGroup(list, 'favorites').map((b) =>
							b.kind === 'user' && moving === b.id ? (
								<Row
									key={b.id}
									id={`bq-${b.id}`}
									className="row--moving"
									icon={Move}
									label={b.name}
									hint={t('▲ ▼ verschieben · OK fertig')}
									onOk={endMove}
									onAction={(e) => {
										if (e.action === 'up' || e.action === 'down') return shift(b.id, e.action === 'up' ? -1 : 1), true;
										if (e.action === 'yellow' || e.action === 'back' || e.action === 'exit') return endMove(), e.action !== 'exit';
										return true;
									}}
								/>
							) : b.kind === 'user' ? (
								<TextField
									key={b.id}
									id={`bq-${b.id}`}
									icon={FolderHeart}
									label={b.name}
									hint={`${t(KIND[b.kind])} · ${count(b.count)} · ${t('OK umbenennen, Gelb verschieben')}`}
									value={b.name}
									onChange={(v) => rename(b, v)}
									onAction={(e) => {
										if (e.action === 'yellow' && !moving) return setMoving(b.id), true;
									}}
								/>
							) : (
								<Row key={b.id} id={`bq-${b.id}`} icon={b.kind === 'favorites' ? Heart : Tv} label={bouquetName(b)} hint={`${t(KIND[b.kind])} · ${count(b.count)}`} value={<Lock className="svalue__lock" />} />
							),
						)}
					</SGroup>
				)}
			</SectionLoad>
			<SectionLoad state={radio}>
				{(list) => (
					<SGroup title={t('Radio-Listen')}>
						{inGroup(list, 'favorites').map((b) => (
							<Row key={b.id} id={`bq-${b.id}`} icon={Radio} label={bouquetName(b)} hint={`${t(KIND[b.kind])} · ${count(b.count)}`} />
						))}
					</SGroup>
				)}
			</SectionLoad>
		</Group>
	);
}
