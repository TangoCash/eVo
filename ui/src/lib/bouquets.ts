/* The lists come in two groups, as neutrino keeps them:
 *
 *   favorites  evo's Favoriten, the user's own lists (ubouquets.xml — the
 *              favourites of neutrino) and Alle Sender (last, evod
 *              lists it after the others)
 *   provider   the lists by provider from the scan (bouquets.xml) and the
 *              groups of IPTV playlists — 200 and more, so they only show
 *              when asked for (yellow in the channel list)
 */
import type { Backend } from '../api/backend';
import type { Bouquet, Channel } from '../api/types';
import { t } from './i18n';

export type BouquetGroup = 'favorites' | 'provider';

export const groupOf = (b: Bouquet): BouquetGroup => (b.kind === 'provider' || b.kind === 'iptv' ? 'provider' : 'favorites');

/** the lists to offer: empty favourites are left out (the list editor
 *  in the settings keeps them) */
export const offered = (l: Bouquet[]): Bouquet[] => l.filter((b) => b.kind !== 'favorites' || b.count > 0);

export const inGroup = (l: Bouquet[] | undefined, g: BouquetGroup): Bouquet[] => (l ?? []).filter((b) => groupOf(b) === g);

/** the name to show: evod names its own lists (Favoriten, Alle Sender,
    Alle Radiosender) in German, they follow the interface's language;
    the user's and the providers' lists keep their names */
export const bouquetName = (b: Bouquet): string => (b.kind === 'favorites' || b.kind === 'all' ? t(b.name) : b.name);

export const GROUP_LABEL: Record<BouquetGroup, string> = { favorites: 'Favoriten', provider: 'Anbieter' };

/** the list a channel is in, for a guide to start with: the first own list
 *  (favourites, user lists) that has it, else the provider list of its
 *  provider, else all channels. l: the lists of its kind (TV or radio). */
export async function listOf(api: Backend, ch: Channel, l: Bouquet[]): Promise<Bouquet | undefined> {
	for (const b of l)
		if ((b.kind === 'favorites' || b.kind === 'user') && b.count > 0) {
			const chs = await api.channels(b.id).catch(() => [] as Channel[]);
			if (chs.some((c) => c.id === ch.id)) return b;
		}
	return (ch.provider && l.find((b) => groupOf(b) === 'provider' && b.name === ch.provider)) || l.find((b) => b.kind === 'all');
}
