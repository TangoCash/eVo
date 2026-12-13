/* Empfang → "Von Neutrino übernehmen": neutrino's channel lists, favourites,
 * tuner settings and what evo took from neutrino.conf (weather place and
 * key, TMDB key, recording directory, logo directory) into evo's own files again. Each part
 * is its module's POST /<part>/import {mode}:
 *   merge      neutrino's channels and lists added to evo's, what evo lacks filled in
 *   overwrite  neutrino's replace evo's (evo's favourites stay where their channels are left)
 */
import { useState } from 'react';
import { Check, CircleAlert } from 'lucide-react';
import type { NeutrinoImportPart } from '../../api/types';
import { useApp } from '../../lib/store';
import { Dialog } from '../../components/Dialog';
import { Button } from '../../components/controls';
import { t } from '../../lib/i18n';
import './NeutrinoImport.css';

type Mode = 'overwrite' | 'merge';

const PARTS: { part: NeutrinoImportPart; feature: string; label: string }[] = [
	{ part: 'channels', feature: 'channel-lists', label: 'Senderlisten und Favoriten' },
	{ part: 'tuners', feature: 'tuners', label: 'Tunereinstellungen' },
	{ part: 'recordings', feature: 'recordings', label: 'Aufnahmeverzeichnis' },
	{ part: 'weather', feature: 'weather', label: 'Wetter: Ort und API-Schlüssel' },
	{ part: 'meta', feature: 'tmdb', label: 'TMDB-Schlüssel' },
	{ part: 'logos', feature: 'channel-logos', label: 'Logo-Verzeichnis' },
];

const n = (v: unknown) => (typeof v === 'number' ? v : 0);

/** one line on what a part did */
function summary(part: NeutrinoImportPart, mode: Mode, r: Record<string, unknown>): string {
	switch (part) {
		case 'channels':
			return mode === 'overwrite'
				? t('{n} Sender in {lists} Listen', { n: n(r.channels), lists: n(r.lists) })
				: [t('{n} Sender neu', { n: n(r.channelsAdded) }), t('{n} geändert', { n: n(r.channelsUpdated) }), t('{n} Listen neu', { n: n(r.listsAdded) }), t('{n} ergänzt', { n: n(r.listsGrown) }), t('{n} Favoriten neu', { n: n(r.favoritesAdded) })].join(' · ');
		case 'tuners':
			return n(r.tunersChanged) ? `${t('{n} Tuner geändert', { n: n(r.tunersChanged) })}${n(r.lnbsAdded) ? ` (${t('{n} Satelliten neu', { n: n(r.lnbsAdded) })})` : ''}` : t('unverändert');
		case 'recordings':
			return typeof r.dir === 'string' ? r.dir : t('unverändert');
		case 'weather':
			return [r.place ? t('Ort übernommen') : '', r.key ? t('Schlüssel übernommen') : ''].filter(Boolean).join(' · ') || t('unverändert');
		case 'meta':
			return r.key ? t('Schlüssel übernommen') : t('unverändert');
		case 'logos':
			return r.added && typeof r.dir === 'string' ? r.dir : t('unverändert');
	}
}

export function NeutrinoImportDialog({ onClose, onDone }: { onClose: () => void; onDone: () => void }) {
	const app = useApp();
	const parts = PARTS.filter((p) => app.has(p.feature));
	const [mode, setMode] = useState<Mode | null>(null);
	const [results, setResults] = useState<Record<string, { ok: boolean; text: string }>>({});
	const done = !!mode && parts.every((p) => results[p.part]);

	const run = async (m: Mode) => {
		setMode(m);
		for (const p of parts) {
			try {
				const r = await app.api.importFromNeutrino(p.part, m);
				setResults((x) => ({ ...x, [p.part]: { ok: true, text: summary(p.part, m, r) } }));
			} catch (e: any) {
				setResults((x) => ({ ...x, [p.part]: { ok: false, text: e.message } }));
			}
		}
		// the favourites the store shows
		app.api.channels('fav').then((l) => app.syncFavorites(l.map((c) => c.id)), () => undefined);
		onDone();
	};

	return (
		<Dialog
			title={t('Von Neutrino übernehmen')}
			help="settings/reception/import"
			onClose={() => (mode && !done ? undefined : onClose())}
			footer={
				!mode ? (
					<>
						<Button id="ni-cancel" onOk={onClose}>
							{t('Abbrechen')}
						</Button>
						<Button id="ni-merge" variant="primary" onOk={() => run('merge')} autoFocus>
							{t('Zusammenführen')}
						</Button>
						<Button id="ni-overwrite" variant="danger" onOk={() => run('overwrite')}>
							{t('Überschreiben')}
						</Button>
					</>
				) : done ? (
					<Button id="ni-close" variant="primary" onOk={onClose} autoFocus>
						{t('Fertig')}
					</Button>
				) : undefined
			}
		>
			{!mode && (
				<>
					<p className="dialog__text">
						{t('Neutrinos Listen und Einstellungen noch einmal in evos eigene Dateien übernehmen – nach einem Suchlauf oder neuen Favoriten in Neutrino.')}
					</p>
					<ul className="nimport__list">
						{parts.map((p) => (
							<li key={p.part}>{t(p.label)}</li>
						))}
					</ul>
					<p className="dialog__text muted">
						<b>{t('Zusammenführen')}</b> {t('fügt neue Sender und Listen hinzu, ergänzt gleichnamige Listen und Favoriten und füllt fehlende Einstellungen.')} <b>{t('Überschreiben')}</b>{' '}
						{t('ersetzt evos Listen und Einstellungen durch Neutrinos; evos Favoriten bleiben, soweit ihre Sender noch da sind.')}
					</p>
				</>
			)}
			{mode && (
				<ul className="nimport__results">
					{parts.map((p) => {
						const r = results[p.part];
						return (
							<li key={p.part}>
								{r ? r.ok ? <Check className="nimport__ok" /> : <CircleAlert className="nimport__err" /> : <span className="spinner nimport__spin" />}
								<span className="nimport__label">{t(p.label)}</span>
								<span className="nimport__text muted">{r?.text ?? '…'}</span>
							</li>
						);
					})}
				</ul>
			)}
		</Dialog>
	);
}
