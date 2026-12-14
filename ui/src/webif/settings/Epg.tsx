/* TV-Programm (screens/settings/Epg.tsx): sources, XMLTV addresses,
 * refresh, time zone. */
import { useState } from 'react';
import type { EpgSettings, SystemSettings } from '../../api/types';
import { dayLabel, hhmm } from '../../lib/format';
import { t } from '../../lib/i18n';
import { Card, Field, Loading, SelectField, ToggleField, useSettingsObj, type SP } from './common';

const ZONES = ['Europe/Berlin', 'Europe/Vienna', 'Europe/Zurich', 'Europe/Amsterdam', 'Europe/Brussels', 'Europe/Paris', 'Europe/London', 'Europe/Warsaw', 'Europe/Istanbul', 'UTC'];

/** the last full pass, else how far the first one is */
function epgState(e: EpgSettings): string {
	if (e.updated) return t('zuletzt {when}', { when: `${dayLabel(e.updated)} ${hhmm(e.updated)}` });
	if (e.scan && e.scan.total > 0) return t('erster Durchlauf: {n} von {total} Transpondern', { n: e.scan.visited, total: e.scan.total });
	return t('noch nie');
}

export function EpgSection({ api, notify, fail }: SP) {
	const epg = useSettingsObj<EpgSettings>(() => api.epgSettings(), (x) => api.setEpgSettings(x), fail, [api]);
	const sys = useSettingsObj<SystemSettings>(() => api.systemSettings(), (x) => api.setSystemSettings(x), fail, [api]);
	const [url, setUrl] = useState('');
	const [busy, setBusy] = useState(false);
	const e = epg.data;
	if (!e) return <Loading data={e} />;
	const add = () => {
		const v = url.trim();
		if (!/^https?:\/\/./.test(v)) return notify(t('Die Adresse muss mit http:// oder https:// beginnen'), true);
		if (e.xmltvUrls.includes(v)) return setUrl('');
		epg.patch({ xmltvUrls: [...e.xmltvUrls, v] }).then(() => setUrl(''));
	};
	const refresh = () => {
		setBusy(true);
		api.refreshEpg()
			.then(() => {
				notify(t('TV-Programm wird aktualisiert'));
				epg.reload();
			}, fail)
			.finally(() => setBusy(false));
	};
	return (
		<>
			<Card title={t('Quellen')}>
				<ToggleField label={t('Aus dem Sendesignal (EIT)')} hint={t('jetzt/danach und bis zu 7 Tage, je nach Sender')} value={e.sources.dvb} onChange={(dvb) => epg.patch({ sources: { ...e.sources, dvb } })} />
				<ToggleField label={t('XMLTV aus dem Netz')} hint={t('für IPTV und Sender ohne eigene Daten; Zuordnung über tvg-id')} value={e.sources.xmltv} onChange={(xmltv) => epg.patch({ sources: { ...e.sources, xmltv } })} />
			</Card>
			<Card title={t('Aktualisierung')}>
				<SelectField label={t('Tage im Voraus')} value={e.days} options={[1, 3, 7, 10, 14].map((d) => ({ value: d, label: d === 1 ? t('1 Tag') : t('{n} Tage', { n: d }) }))} onChange={(days) => epg.patch({ days })} />
				<SelectField label={t('Automatisch laden')} value={e.updateHours} options={[3, 6, 12, 24].map((h) => ({ value: h, label: t('alle {n} Stunden', { n: h }) }))} onChange={(updateHours) => epg.patch({ updateHours })} />
				<Field label={t('Jetzt aktualisieren')} hint={epgState(e)}>
					<button disabled={busy} onClick={refresh}>
						{t('Aktualisieren')}
					</button>
				</Field>
				{sys.data && <SelectField label={t('Zeitzone')} value={sys.data.timezone} options={ZONES.map((z) => ({ value: z, label: z.replace('_', ' ') }))} onChange={(timezone) => sys.patch({ timezone })} />}
			</Card>
			{e.sources.xmltv && !!e.xmltv?.length && (
				<Card title={t('XMLTV geladen')} wide>
					{e.xmltv.map((x) => (
						<Field
							key={x.url}
							label={<span className="clip">{x.url}</span>}
							hint={
								x.error
									? t('Fehler: {error}', { error: x.error })
									: `${t('{n} Sender', { n: x.channels })} · ${t('{n} Sendungen', { n: x.events })}${x.loaded ? ' · ' + t('zuletzt {when}', { when: `${dayLabel(x.loaded)} ${hhmm(x.loaded)}` }) : ''}`
							}
						>
							<span className={'wi-badge ' + (x.error ? 'err' : 'ok')}>{x.error ? t('Fehler') : t('geladen')}</span>
						</Field>
					))}
				</Card>
			)}
			{e.sources.xmltv && (
				<Card title={t('XMLTV-Adressen')} wide note={t('Adressen aus Playlists (url-tvg) kommen automatisch dazu. .xml und .xml.gz werden gelesen.')}>
					<ul className="wi-set-list">
						{e.xmltvUrls.map((u) => (
							<li key={u}>
								<span className="grow clip">{u}</span>
								<button className="small danger" onClick={() => confirm(t('Adresse entfernen?') + '\n' + u) && epg.patch({ xmltvUrls: e.xmltvUrls.filter((x) => x !== u) })}>
									{t('Entfernen')}
								</button>
							</li>
						))}
					</ul>
					<div className="wi-row">
						<input className="wi-input grow" type="url" value={url} placeholder="https://…/epg.xml.gz" onChange={(x) => setUrl(x.target.value)} onKeyDown={(x) => x.key === 'Enter' && add()} />
						<button onClick={add}>{t('Hinzufügen')}</button>
					</div>
				</Card>
			)}
		</>
	);
}
