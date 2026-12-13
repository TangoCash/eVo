/* The lists come in two groups, as neutrino keeps them:
 *
 *   favorites  evo's Favoriten, the user's own lists (ubouquets.xml — the
 *              favourites of neutrino) and Alle Sender
 *   provider   the lists by provider from the scan (bouquets.xml) and the
 *              groups of IPTV playlists — 200 and more, so they only show
 *              when asked for (yellow in the channel list)
 */
import type { Bouquet } from '../api/types';

export type BouquetGroup = 'favorites' | 'provider';

export const groupOf = (b: Bouquet): BouquetGroup => (b.kind === 'provider' || b.kind === 'iptv' ? 'provider' : 'favorites');

export const inGroup = (l: Bouquet[] | undefined, g: BouquetGroup): Bouquet[] => (l ?? []).filter((b) => groupOf(b) === g);

export const GROUP_LABEL: Record<BouquetGroup, string> = { favorites: 'Favoriten', provider: 'Anbieter' };
