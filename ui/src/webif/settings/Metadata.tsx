/* Film- & Serieninfos (screens/settings/Metadata.tsx): TMDB and TheTVDB,
 * their keys (stored on the box, never shown again), language, cache. */
import { useState } from 'react';
import type { MetaProvider, MetaProviderSettings, MetaSettings, MetaSettingsInput } from '../../api/types';
import { bytes } from '../../lib/format';
import { t } from '../../lib/i18n';
import { Card, Field, Loading, SelectField, ToggleField, useLoad, type SP } from './common';

const LANGUAGES = [
	{ value: 'de', label: 'Deutsch' },
	{ value: 'en', label: 'English' },
	{ value: 'fr', label: 'Français' },
	{ value: 'it', label: 'Italiano' },
	{ value: 'es', label: 'Español' },
	{ value: 'nl', label: 'Nederlands' },
	{ value: 'pl', label: 'Polski' },
	{ value: 'tr', label: 'Türkçe' },
];

const STATUS: Record<NonNullable<MetaProviderSettings['status']>, { text: string; cls: string }> = {
	ok: { text: 'verbunden', cls: 'ok' },
	'invalid-key': { text: 'Schlüssel ungültig', cls: 'err' },
	unreachable: { text: 'nicht erreichbar', cls: 'err' },
};

/** a key or PIN: only whether one is stored; a new one replaces it */
function SecretRow({ label, hint, isSet, disabled, onSet, onClear, status }: { label: string; hint?: string; isSet: boolean; disabled?: boolean; onSet: (v: string) => void; onClear: () => void; status?: MetaProviderSettings['status'] }) {
	const [v, setV] = useState('');
	return (
		<Field label={label} hint={hint}>
			{isSet && status && <span className={'wi-badge ' + STATUS[status].cls}>{t(STATUS[status].text)}</span>}
			<input className="wi-input" style={{ width: '14em' }} type="password" autoComplete="off" value={v} disabled={disabled} placeholder={isSet ? t('gespeichert') : t('nicht gesetzt')} onChange={(e) => setV(e.target.value)} onKeyDown={(e) => e.key === 'Enter' && v.trim() && (onSet(v.trim()), setV(''))} />
			<button className="small" disabled={disabled || !v.trim()} onClick={() => (onSet(v.trim()), setV(''))}>
				{t('Speichern')}
			</button>
			{isSet && (
				<button className="small danger" disabled={disabled} onClick={() => confirm(t('{what} entfernen?', { what: label })) && onClear()}>
					{t('Entfernen')}
				</button>
			)}
		</Field>
	);
}

export function MetadataSection({ api, notify, fail, has }: SP) {
	const meta = useLoad<MetaSettings>(() => api.metaSettings(), [api]);
	const [testing, setTesting] = useState<MetaProvider | null>(null);
	const m = meta.data;
	if (!m) return <Loading data={m} />;
	const save = (x: MetaSettingsInput, done?: string) =>
		api.setMetaSettings(x).then((v) => {
			meta.set(v);
			if (done) notify(done);
		}, fail);
	const test = (p: MetaProvider) => {
		setTesting(p);
		api.testMeta(p)
			.then((r) => {
				notify(r.status === 'ok' ? t('Verbindung klappt') : t(STATUS[r.status ?? 'unreachable'].text), r.status !== 'ok');
				meta.reload();
			}, fail)
			.finally(() => setTesting(null));
	};
	const tmdb = has('tmdb'),
		tvdb = has('tvdb');
	return (
		<>
			{tmdb && (
				<Card title="TMDB" note={t('Kostenloser Schlüssel: themoviedb.org → Einstellungen → API')}>
					<ToggleField label={t('TMDB verwenden')} value={m.tmdb.enabled} onChange={(enabled) => save({ tmdb: { enabled } })} />
					<SecretRow label={t('API-Schlüssel')} isSet={m.tmdb.hasKey} status={m.tmdb.status} disabled={!m.tmdb.enabled} onSet={(apiKey) => save({ tmdb: { apiKey } }, t('Schlüssel gespeichert'))} onClear={() => save({ tmdb: { apiKey: '' } }, t('Schlüssel entfernt'))} />
					<Field label={t('Verbindung prüfen')}>
						<button disabled={!m.tmdb.enabled || !m.tmdb.hasKey || testing !== null} onClick={() => test('tmdb')}>
							{testing === 'tmdb' ? '…' : t('Prüfen')}
						</button>
					</Field>
				</Card>
			)}
			{tvdb && (
				<Card title="TheTVDB">
					<ToggleField label={t('TheTVDB verwenden')} value={m.tvdb.enabled} onChange={(enabled) => save({ tvdb: { enabled } })} />
					<SecretRow label={t('API-Schlüssel')} isSet={m.tvdb.hasKey} status={m.tvdb.status} disabled={!m.tvdb.enabled} onSet={(apiKey) => save({ tvdb: { apiKey } }, t('Schlüssel gespeichert'))} onClear={() => save({ tvdb: { apiKey: '' } }, t('Schlüssel entfernt'))} />
					<SecretRow label={t('Abonnenten-PIN')} hint={t('nur bei Schlüsseln für Abonnenten')} isSet={m.tvdb.hasPin} disabled={!m.tvdb.enabled} onSet={(pin) => save({ tvdb: { pin } }, t('PIN gespeichert'))} onClear={() => save({ tvdb: { pin: '' } }, t('PIN entfernt'))} />
					<Field label={t('Verbindung prüfen')}>
						<button disabled={!m.tvdb.enabled || !m.tvdb.hasKey || testing !== null} onClick={() => test('tvdb')}>
							{testing === 'tvdb' ? '…' : t('Prüfen')}
						</button>
					</Field>
				</Card>
			)}
			<Card title={t('Anzeige')}>
				<SelectField label={t('Sprache')} hint={t('fehlt ein Text in dieser Sprache, kommt der englische')} value={m.language} options={LANGUAGES} onChange={(language) => save({ language })} />
				{tmdb && tvdb && (
					<SelectField<MetaProvider>
						label={t('Serien zuerst bei')}
						hint={t('Filme kommen immer von TMDB')}
						value={m.seriesProvider}
						options={[
							{ value: 'tmdb', label: 'TMDB' },
							{ value: 'tvdb', label: 'TheTVDB' },
						]}
						onChange={(seriesProvider) => save({ seriesProvider })}
					/>
				)}
				{has('recordings') && <ToggleField label={t('Aufnahmen automatisch zuordnen')} hint={t('jede neue Aufnahme im Hintergrund nachschlagen')} value={m.autoRecordings} onChange={(autoRecordings) => save({ autoRecordings })} />}
				{has('epg') && <ToggleField label={t('Bilder im TV-Programm')} hint={t('Poster und Hintergrund in den Sendungsdetails')} value={m.showInEpg} onChange={(showInEpg) => save({ showInEpg })} />}
			</Card>
			<Card title={t('Zwischenspeicher')}>
				<SelectField label={t('Aufbewahren')} value={m.cacheDays} options={[7, 14, 30, 90].map((d) => ({ value: d, label: t('{n} Tage', { n: d }) }))} onChange={(cacheDays) => save({ cacheDays })} />
				<Field label={t('Zwischenspeicher leeren')} hint={m.cacheSize !== undefined ? t('belegt {size}', { size: bytes(m.cacheSize) }) : undefined}>
					<button
						className="danger"
						onClick={() =>
							confirm(t('Zwischenspeicher leeren?')) &&
							api.clearMetaCache().then(() => {
								notify(t('Zwischenspeicher geleert'));
								meta.reload();
							}, fail)
						}
					>
						{t('Leeren')}
					</button>
				</Field>
			</Card>
		</>
	);
}
