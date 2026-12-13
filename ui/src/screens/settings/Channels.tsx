/* Senderverwaltung: the lists, which ones can be renamed, where sorting
 * happens (in the channel list itself: red = edit mode). */
import { FolderHeart, Heart, ListTree, Lock, Radio, Tv } from 'lucide-react';
import type { Bouquet } from '../../api/types';
import { useApp } from '../../lib/store';
import { useAsync } from '../../lib/hooks';
import { Row, TextField } from '../../components/controls';
import { Group } from '../../components/Nav';
import { SGroup, SectionLoad } from './common';
import { inGroup } from '../../lib/bouquets';

const KIND: Record<Bouquet['kind'], string> = { favorites: 'Favoriten', user: 'Favoritenliste (ubouquets.xml)', provider: 'Anbieter', iptv: 'IPTV', all: 'Alle Sender' };

export function ChannelSettings() {
	const app = useApp();
	const tv = useAsync(() => app.api.bouquets(false), [app.api]);
	const radio = useAsync(() => app.api.bouquets(true), [app.api]);

	const rename = async (b: Bouquet, name: string) => {
		if (!name.trim() || name === b.name) return;
		try {
			await app.api.renameBouquet(b.id, name.trim());
			tv.set((tv.data ?? []).map((x) => (x.id === b.id ? { ...x, name: name.trim() } : x)));
			app.toast(`Liste heißt jetzt „${name.trim()}“`, 'ok');
		} catch (e: any) {
			app.toast(e.message, 'error');
		}
	};

	return (
		<Group id="set-channels" className="sbody">
			<SGroup title="Favoriten">
				<Row id="go-favs" icon={Heart} label="Favoriten verwalten" hint="hinzufügen, entfernen, Reihenfolge" chevron autoFocus onOk={() => app.go({ name: 'favorites' })} />
				<Row id="go-list" icon={ListTree} label="Sender sortieren und löschen" hint="in der Senderliste: OK im TV-Bild, dann Rot für den Bearbeiten-Modus" chevron onOk={() => app.toTv()} />
			</SGroup>
			<SectionLoad state={tv}>
				{(list) => (
					<SGroup
						title="TV-Listen"
						note={`Dazu ${inGroup(list, 'provider').length} Anbieter-Listen aus dem Suchlauf (bouquets.xml) und den IPTV-Playlists – in der Senderliste mit Gelb; sie lassen sich nicht umbenennen.`}
					>
						{inGroup(list, 'favorites').map((b) =>
							b.kind === 'user' ? (
								<TextField key={b.id} id={`bq-${b.id}`} icon={FolderHeart} label={b.name} hint={`${KIND[b.kind]} · ${b.count} Sender · OK zum Umbenennen`} value={b.name} onChange={(v) => rename(b, v)} />
							) : (
								<Row key={b.id} id={`bq-${b.id}`} icon={b.kind === 'favorites' ? Heart : Tv} label={b.name} hint={`${KIND[b.kind]} · ${b.count} Sender`} value={<Lock className="svalue__lock" />} />
							),
						)}
					</SGroup>
				)}
			</SectionLoad>
			<SectionLoad state={radio}>
				{(list) => (
					<SGroup title="Radio-Listen">
						{inGroup(list, 'favorites').map((b) => (
							<Row key={b.id} id={`bq-${b.id}`} icon={Radio} label={b.name} hint={`${KIND[b.kind]} · ${b.count} Sender`} />
						))}
					</SGroup>
				)}
			</SectionLoad>
		</Group>
	);
}
