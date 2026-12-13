/* Film- & Serieninfos: TMDB and TheTVDB keys, language, what is looked up,
 * the cache. Keys go to evod and never come back (docs/ARCHITECTURE.md
 * "Metadata"); the UI only learns whether one is stored and if it works. */
import { useState } from 'react';
import { CalendarClock, CheckCircle2, Clapperboard, Database, Film, Globe, ListVideo, Trash2, Tv } from 'lucide-react';
import type { MetaProvider, MetaProviderSettings, MetaSettings, MetaSettingsInput } from '../../api/types';
import { useApp } from '../../lib/store';
import { Row, Select, Toggle } from '../../components/controls';
import { Group } from '../../components/Nav';
import { Badge } from '../../components/display';
import { Confirm } from '../../components/Dialog';
import { bytes } from '../../lib/format';
import { t } from '../../lib/i18n';
import { SGroup, SecretField, SectionLoad, useSettings } from './common';

const STATUS: Record<NonNullable<MetaProviderSettings['status']>, { text: string; kind: 'ok' | 'error' | 'warn' }> = {
	ok: { text: 'verbunden', kind: 'ok' },
	'invalid-key': { text: 'Schlüssel ungültig', kind: 'error' },
	unreachable: { text: 'nicht erreichbar', kind: 'warn' },
};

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

export function MetadataSettings() {
	const app = useApp();
	const meta = useSettings<MetaSettings, MetaSettingsInput>(() => app.api.metaSettings(), (p) => app.api.setMetaSettings(p), [app.api]);
	const [testing, setTesting] = useState<MetaProvider | null>(null);
	const [clearing, setClearing] = useState(false);
	const tmdb = app.has('tmdb');
	const tvdb = app.has('tvdb');

	/* keys are saved at once, not debounced: there is nothing to undo */
	const save = async (p: MetaSettingsInput, msg: string) => {
		try {
			const m = await app.api.setMetaSettings(p);
			meta.set(m);
			syncEpg(m);
			app.toast(msg, 'ok');
		} catch (e: any) {
			app.toast(e.message, 'error');
		}
	};
	const syncEpg = (m: MetaSettings) => app.setMetaInEpg(m.showInEpg && ((m.tmdb.enabled && m.tmdb.hasKey) || (m.tvdb.enabled && m.tvdb.hasKey)));

	const test = async (p: MetaProvider) => {
		setTesting(p);
		try {
			const r = await app.api.testMeta(p);
			meta.set({ ...meta.data!, [p]: { ...meta.data![p], ...r } });
			app.toast(r.status === 'ok' ? t('Verbindung klappt') : t(STATUS[r.status ?? 'unreachable'].text), r.status === 'ok' ? 'ok' : 'error');
		} catch (e: any) {
			app.toast(e.message, 'error');
		}
		setTesting(null);
	};

	const status = (s: MetaProviderSettings) => (s.hasKey && s.status ? <Badge kind={STATUS[s.status].kind}>{t(STATUS[s.status].text)}</Badge> : undefined);

	return (
		<Group id="set-meta" className="sbody">
			<SectionLoad state={meta}>
				{(m) => (
					<>
						{tmdb && (
							<SGroup title="TMDB" note={t('Für Filme und Serien. Einen kostenlosen API-Schlüssel (v3) gibt es nach der Anmeldung auf themoviedb.org unter Einstellungen → API.')}>
								<Toggle id="meta-tmdb" icon={Film} label={t('TMDB verwenden')} value={m.tmdb.enabled} onChange={(enabled) => save({ tmdb: { enabled } }, enabled ? t('TMDB an') : t('TMDB aus'))} autoFocus />
								<SecretField id="meta-tmdb-key" label={t('API-Schlüssel')} hint={m.tmdb.hasKey ? t('OK für einen neuen, Rot zum Entfernen') : t('OK zum Eingeben')} isSet={m.tmdb.hasKey} status={status(m.tmdb)} disabled={!m.tmdb.enabled} onSet={(apiKey) => save({ tmdb: { apiKey } }, t('Schlüssel gespeichert'))} onClear={() => save({ tmdb: { apiKey: '' } }, t('Schlüssel entfernt'))} />
								<Row id="meta-tmdb-test" icon={CheckCircle2} label={t('Verbindung prüfen')} disabled={!m.tmdb.enabled || !m.tmdb.hasKey || testing !== null} onOk={() => test('tmdb')} value={testing === 'tmdb' ? <span className="spin dim">…</span> : undefined} />
							</SGroup>
						)}
						{tvdb && (
							<SGroup title="TheTVDB" note={t('Für Serien, mit Episodenführern auch für ältere und internationale Serien. API-Schlüssel (v4) und, bei Abonnenten-Schlüsseln, die PIN aus dem Konto auf thetvdb.com.')}>
								<Toggle id="meta-tvdb" icon={Tv} label={t('TheTVDB verwenden')} value={m.tvdb.enabled} onChange={(enabled) => save({ tvdb: { enabled } }, enabled ? t('TheTVDB an') : t('TheTVDB aus'))} autoFocus={!tmdb} />
								<SecretField id="meta-tvdb-key" label={t('API-Schlüssel')} hint={m.tvdb.hasKey ? t('OK für einen neuen, Rot zum Entfernen') : t('OK zum Eingeben')} isSet={m.tvdb.hasKey} status={status(m.tvdb)} disabled={!m.tvdb.enabled} onSet={(apiKey) => save({ tvdb: { apiKey } }, t('Schlüssel gespeichert'))} onClear={() => save({ tvdb: { apiKey: '' } }, t('Schlüssel entfernt'))} />
								<SecretField id="meta-tvdb-pin" label={t('Abonnenten-PIN')} hint={t('nur bei Schlüsseln für Abonnenten')} isSet={m.tvdb.hasPin} disabled={!m.tvdb.enabled} onSet={(pin) => save({ tvdb: { pin } }, t('PIN gespeichert'))} onClear={() => save({ tvdb: { pin: '' } }, t('PIN entfernt'))} />
								<Row id="meta-tvdb-test" icon={CheckCircle2} label={t('Verbindung prüfen')} disabled={!m.tvdb.enabled || !m.tvdb.hasKey || testing !== null} onOk={() => test('tvdb')} value={testing === 'tvdb' ? <span className="spin dim">…</span> : undefined} />
							</SGroup>
						)}

						<SGroup title={t('Verwendung')}>
							<Select id="meta-lang" icon={Globe} label={t('Sprache')} hint={t('fehlt ein Text in dieser Sprache, kommt der englische')} value={m.language} options={LANGUAGES} onChange={(language) => meta.patch({ language })} />
							{tmdb && tvdb && (
								<Select
									id="meta-series"
									icon={ListVideo}
									label={t('Serien zuerst bei')}
									hint={t('Filme kommen immer von TMDB')}
									value={m.seriesProvider}
									options={[
										{ value: 'tmdb', label: 'TMDB' },
										{ value: 'tvdb', label: 'TheTVDB' },
									]}
									onChange={(seriesProvider) => meta.patch({ seriesProvider })}
								/>
							)}
							{app.has('recordings') && <Toggle id="meta-rec" icon={Clapperboard} label={t('Aufnahmen automatisch zuordnen')} hint={t('jede neue Aufnahme im Hintergrund nachschlagen')} value={m.autoRecordings} onChange={(autoRecordings) => meta.patch({ autoRecordings })} />}
							{app.has('epg') && (
								<Toggle
									id="meta-epg"
									icon={CalendarClock}
									label={t('Bilder im TV-Programm')}
									hint={t('Poster und Hintergrund in den Sendungsdetails')}
									value={m.showInEpg}
									onChange={(showInEpg) => {
										meta.patch({ showInEpg });
										syncEpg({ ...m, showInEpg });
									}}
								/>
							)}
						</SGroup>

						<SGroup title={t('Zwischenspeicher')} note={t('Gefundene Infos und Bilder bleiben auf dem Receiver, damit Listen schnell laden und die Dienste nicht bei jedem Aufruf gefragt werden.')}>
							<Select id="meta-days" icon={Database} label={t('Aufbewahren')} value={m.cacheDays} options={[7, 14, 30, 90].map((d) => ({ value: d, label: t('{n} Tage', { n: d }) }))} onChange={(cacheDays) => meta.patch({ cacheDays })} />
							<Row id="meta-clear" icon={Trash2} label={t('Zwischenspeicher leeren')} hint={m.cacheSize !== undefined ? t('belegt {size}', { size: bytes(m.cacheSize) }) : undefined} onOk={() => setClearing(true)} />
						</SGroup>

						<p className="attribution">{t('Diese Funktion verwendet die TMDB-API und TheTVDB, ist aber von TMDB und TheTVDB weder unterstützt noch zertifiziert.')}</p>
					</>
				)}
			</SectionLoad>

			{clearing && (
				<Confirm
					title={t('Zwischenspeicher leeren?')}
					text={t('Infos und Bilder werden beim nächsten Aufruf neu geladen. Manuelle Zuordnungen bleiben.')}
					confirm={t('Leeren')}
					danger
					onCancel={() => setClearing(false)}
					onConfirm={async () => {
						setClearing(false);
						try {
							await app.api.clearMetaCache();
							meta.reload();
							app.toast(t('Zwischenspeicher geleert'), 'ok');
						} catch (e: any) {
							app.toast(e.message, 'error');
						}
					}}
				/>
			)}
		</Group>
	);
}
