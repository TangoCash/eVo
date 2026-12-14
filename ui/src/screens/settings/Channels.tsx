/* Senderverwaltung: the lists, which ones can be renamed, where sorting
 * happens (in the channel list itself: red = edit mode). */
import { FolderHeart, Heart, ListTree, Lock, Radio, Tv } from 'lucide-react';
import type { Bouquet } from '../../api/types';
import { useApp } from '../../lib/store';
import { useAsync } from '../../lib/hooks';
import { Row, TextField } from '../../components/controls';
import { Group } from '../../components/Nav';
import { SGroup, SectionLoad } from './common';
import { bouquetName, inGroup } from '../../lib/bouquets';
import { t } from '../../lib/i18n';

const KIND: Record<Bouquet['kind'], string> = { favorites: 'Favoriten', user: 'Favoritenliste (ubouquets.xml)', provider: 'Anbieter-Liste', iptv: 'IPTV', all: 'Alle Sender' };

const count = (n: number) => (n === 1 ? t('1 Sender') : t('{n} Sender', { n }));

export function ChannelSettings() {
	const app = useApp();
	const tv = useAsync(() => app.api.bouquets(false), [app.api]);
	const radio = useAsync(() => app.api.bouquets(true), [app.api]);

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
							b.kind === 'user' ? (
								<TextField key={b.id} id={`bq-${b.id}`} icon={FolderHeart} label={b.name} hint={`${t(KIND[b.kind])} · ${count(b.count)} · ${t('OK zum Umbenennen')}`} value={b.name} onChange={(v) => rename(b, v)} />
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
