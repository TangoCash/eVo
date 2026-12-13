/* Artwork and facts from TMDB / TheTVDB (looked up and cached by evod). */
import { useEffect, useState } from 'react';
import { Star } from 'lucide-react';
import type { MetaInfo, MetaProvider, MetaQuery } from '../api/types';
import { useApp } from '../lib/store';
import { Badge, Spinner } from './display';
import { Dialog } from './Dialog';
import { Button } from './controls';
import { Group, Nav } from './Nav';
import { t } from '../lib/i18n';
import './Meta.css';

/* answers live as long as the page: evod caches on disk, this saves the
 * round trips while the user scrolls back and forth */
const cache = new Map<string, MetaInfo | null>();
const keyOf = (q: MetaQuery) => JSON.stringify([q.title, q.subtitle, q.year, q.kind, q.recordingId, q.path]);

/** Looks a programme up once the selection rests for a moment, so scrolling
 *  through a list does not fire a request per row. Errors count as "nothing
 *  found": metadata is decoration, never a reason for an error screen. */
export function useMeta(q: MetaQuery | null, wait = 250): { meta: MetaInfo | null; loading: boolean; replace(m: MetaInfo | null | undefined): void } {
	const { api } = useApp();
	const key = q ? keyOf(q) : '';
	const [state, setState] = useState<{ key: string; meta: MetaInfo | null }>({ key: '', meta: null });

	useEffect(() => {
		if (!q || !q.title) return;
		if (cache.has(key)) {
			setState({ key, meta: cache.get(key)! });
			return;
		}
		let alive = true;
		const t = window.setTimeout(() => {
			api.meta(q).then(
				(m) => {
					cache.set(key, m);
					if (alive) setState({ key, meta: m });
				},
				() => alive && setState({ key, meta: null }),
			);
		}, wait);
		return () => {
			alive = false;
			window.clearTimeout(t);
		};
		// eslint-disable-next-line react-hooks/exhaustive-deps
	}, [api, key]);

	/** after pinning: the new answer, or undefined to ask evod again */
	const replace = (m: MetaInfo | null | undefined) => {
		if (m !== undefined) {
			cache.set(key, m);
			setState({ key, meta: m });
			return;
		}
		cache.delete(key);
		api.meta(q!).then(
			(r) => {
				cache.set(key, r);
				setState({ key, meta: r });
			},
			() => setState({ key, meta: null }),
		);
	};

	if (!q || !q.title) return { meta: null, loading: false, replace };
	if (state.key === key) return { meta: state.meta, loading: false, replace };
	return { meta: cache.get(key) ?? null, loading: !cache.has(key), replace };
}

/** An image that fades in once decoded and stays out of the layout's way
 *  when the URL fails. */
export function MetaImage({ src, className = '', alt = '' }: { src?: string; className?: string; alt?: string }) {
	// status per URL: a cached image fires onLoad before any effect would run
	const [state, setState] = useState<{ src?: string; ok: boolean; error: boolean }>({ ok: false, error: false });
	const cur = state.src === src ? state : { ok: false, error: false };
	if (!src || cur.error) return null;
	return (
		<img
			className={`meta-img ${cur.ok ? 'meta-img--ok' : ''} ${className}`}
			src={src}
			alt={alt}
			decoding="async"
			onLoad={() => setState({ src, ok: true, error: false })}
			onError={() => setState({ src, ok: false, error: true })}
		/>
	);
}

export const PROVIDER_NAME: Record<MetaProvider, string> = { tmdb: 'TMDB', tvdb: 'TheTVDB' };

export function episodeCode(m: MetaInfo) {
	const e = m.episode;
	if (!e) return undefined;
	return `S${String(e.season).padStart(2, '0')}E${String(e.number).padStart(2, '0')}`;
}

/** rating · year · runtime · episode · genres */
export function MetaFacts({ meta, genres = true }: { meta: MetaInfo; genres?: boolean }) {
	const ep = episodeCode(meta);
	return (
		<span className="meta-facts">
			{meta.rating !== undefined && meta.rating > 0 && (
				<span className="meta-facts__rating num">
					<Star />
					{meta.rating.toFixed(1)}
				</span>
			)}
			{meta.year && <span className="num">{meta.year}</span>}
			{meta.runtime && meta.kind === 'movie' && <span className="num">{t('{m} Min.', { m: meta.runtime })}</span>}
			{ep && <span className="num">{ep}</span>}
			{genres && meta.genres.slice(0, 3).map((g) => <Badge key={g}>{g}</Badge>)}
		</span>
	);
}

/** "Daten: TMDB" — both providers ask for attribution wherever their data shows */
export function ProviderMark({ meta }: { meta: MetaInfo }) {
	return (
		<span className="meta-source">
			{t('Daten: {provider}', { provider: PROVIDER_NAME[meta.provider] })}
			{meta.match === 'fuzzy' && ` · ${t('unsicherer Treffer')}`}
			{meta.match === 'pinned' && ` · ${t('manuell zugeordnet')}`}
		</span>
	);
}

export function MetaCast({ meta, max = 6 }: { meta: MetaInfo; max?: number }) {
	if (!meta.cast.length && !meta.directors?.length) return null;
	return (
		<div className="meta-cast">
			{meta.directors?.length ? (
				<span className="meta-cast__line">
					<span className="dim">{t('Regie')}</span> {meta.directors.join(', ')}
				</span>
			) : null}
			{meta.cast.length > 0 && (
				<span className="meta-cast__line clip-2">
					<span className="dim">{t('Mit')}</span>{' '}
					{meta.cast.slice(0, max).map((p, i) => (
						<span key={p.name + i}>
							{i > 0 && ', '}
							{p.name}
							{p.role && <span className="dim"> ({p.role})</span>}
						</span>
					))}
				</span>
			)}
		</div>
	);
}

/** Pick the right TMDB/TVDB entry by hand when the automatic match is wrong. */
export function MetaMatchDialog({ query, current, onPick, onClose }: { query: MetaQuery; current: MetaInfo | null; onPick: (m: MetaInfo | null) => void; onClose: () => void }) {
	const { api, toast } = useApp();
	const [list, setList] = useState<MetaInfo[] | null>(null);
	useEffect(() => {
		let alive = true;
		api.metaSearch(query).then(
			(l) => alive && setList(l),
			(e) => {
				if (!alive) return;
				toast(e.message, 'error');
				setList([]);
			},
		);
		return () => {
			alive = false;
		};
		// eslint-disable-next-line react-hooks/exhaustive-deps
	}, [api]);

	return (
		<Dialog
			title={t('Treffer für „{title}“', { title: query.title })}
			help="recordings/match"
			wide
			onClose={onClose}
			footer={
				<>
					{current?.match === 'pinned' && (
						<Button id="mm-auto" onOk={() => onPick(null)}>
							{t('Automatisch zuordnen')}
						</Button>
					)}
					<Button id="mm-close" variant="ghost" onOk={onClose} autoFocus={list?.length === 0}>
						{t('Abbrechen')}
					</Button>
				</>
			}
		>
			{!list ? (
				<Spinner label={t('Suche bei TMDB und TheTVDB…')} />
			) : !list.length ? (
				<p className="dialog__text">{t('Nichts gefunden.')}</p>
			) : (
				<Group id="meta-match" className="mm">
					{list.map((m, i) => (
						<Nav key={m.provider + m.id} id={`mm-${i}`} className={`mm__item ${current?.id === m.id && current.provider === m.provider ? 'mm__item--current' : ''}`} autoFocus={i === 0} onOk={() => onPick(m)}>
							<span className="mm__poster">
								<MetaImage src={m.poster} />
							</span>
							<span className="mm__title clip-2">{m.title}</span>
							<span className="mm__sub dim">
								{m.kind === 'series' ? t('Serie') : t('Film')}
								{m.year ? ` · ${m.year}` : ''} · {PROVIDER_NAME[m.provider]}
							</span>
						</Nav>
					))}
				</Group>
			)}
		</Dialog>
	);
}
