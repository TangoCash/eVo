/* The web interface's list choice (channels, programme guide): TV and
 * Radio show the own lists (favourites, all, user bouquets), Provider the
 * providers' lists of both, IPTV the playlists' groups. */
import { useEffect, useRef, useState } from 'react';
import type { Backend } from '../api/backend';
import type { Bouquet, Channel } from '../api/types';
import { bouquetName, groupOf, listOf, modeOf, offered } from '../lib/bouquets';
import { t } from '../lib/i18n';

export type ListMode = 'tv' | 'radio' | 'iptv' | 'provider';

/** start: a channel whose list to begin with (the one on air), used once,
 *  when it is known and nothing was chosen yet */
export function useBouquets(api: Backend, fail: (e: unknown) => void, start?: Channel | null, startBouquet?: string) {
	const [mode, setModeState] = useState<ListMode>('tv');
	const [bouquets, setBouquets] = useState<Bouquet[]>([]);
	const [bouquet, setBouquetState] = useState('');
	// no start channel wanted (undefined): nothing to decide
	const decided = useRef(start === undefined);
	const setMode = (m: ListMode) => {
		decided.current = true;
		setModeState(m);
	};
	const setBouquet = (id: string) => {
		decided.current = true;
		setBouquetState(id);
	};

	useEffect(() => {
		if (decided.current || !start) return;
		decided.current = true;
		const m = modeOf(start);
		api.bouquets(m)
			.then((l) => l.find((b) => b.id === startBouquet) ?? listOf(api, start, l))
			.then((b) => {
				if (!b) return;
				setModeState(groupOf(b) === 'provider' ? 'provider' : m);
				setBouquetState(b.id);
			})
			.catch(() => {});
	}, [api, start, startBouquet]);

	useEffect(() => {
		let gone = false;
		const load =
			mode === 'provider'
				? Promise.all([api.bouquets(false), api.bouquets(true)]).then(([tv, radio]) => [...tv, ...radio].filter((b) => groupOf(b) === 'provider'))
				: api.bouquets(mode).then((l) => offered(l).filter((b) => groupOf(b) !== 'provider'));
		load.then((b) => {
			if (gone) return; // a later choice of mode
			setBouquets(b);
			setBouquetState((cur) => (b.some((x) => x.id === cur) ? cur : (b.find((x) => x.count > 0)?.id ?? '')));
		}).catch(fail);
		return () => {
			gone = true;
		};
	}, [api, mode, fail]);
	return { mode, setMode, bouquets, bouquet, setBouquet };
}

export function BouquetSelect({ list }: { list: ReturnType<typeof useBouquets> }) {
	const { mode, setMode, bouquets, bouquet, setBouquet } = list;
	return (
		<>
			<select value={mode} onChange={(e) => setMode(e.target.value as ListMode)}>
				<option value="tv">TV</option>
				<option value="radio">Radio</option>
				<option value="iptv">IPTV</option>
				<option value="provider">{t('Anbieter')}</option>
			</select>
			<select value={bouquet} onChange={(e) => setBouquet(e.target.value)} className="grow">
				{bouquets.map((b) => (
					<option key={b.id} value={b.id}>
						{bouquetName(b)}
						{mode === 'provider' && b.radio ? ' · Radio' : ''} ({b.count})
					</option>
				))}
			</select>
		</>
	);
}
