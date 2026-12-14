/* TV-Programm: where programme data comes from, how far ahead, when it is
 * refreshed, and the time zone it is shown in. */
import { useState } from 'react';
import { CalendarDays, Clock, Globe, Link, Plus, RefreshCw, Satellite } from 'lucide-react';
import type { EpgSettings, SystemSettings } from '../../api/types';
import { useApp } from '../../lib/store';
import { Row, Select, TextField, Toggle } from '../../components/controls';
import { Group } from '../../components/Nav';
import { Confirm } from '../../components/Dialog';
import { dayLabel, hhmm } from '../../lib/format';
import { SGroup, SectionLoad, useSettings } from './common';
import { t } from '../../lib/i18n';

const ZONES = ['Europe/Berlin', 'Europe/Vienna', 'Europe/Zurich', 'Europe/Amsterdam', 'Europe/Brussels', 'Europe/Paris', 'Europe/London', 'Europe/Warsaw', 'Europe/Istanbul', 'UTC'];

export function EpgSettingsSection() {
	const app = useApp();
	const epg = useSettings<EpgSettings>(() => app.api.epgSettings(), (p) => app.api.setEpgSettings(p), [app.api]);
	const sys = useSettings<SystemSettings>(() => app.api.systemSettings(), (p) => app.api.setSystemSettings(p), [app.api]);
	const [removing, setRemoving] = useState<string | null>(null);
	const [refreshing, setRefreshing] = useState(false);

	const refresh = async () => {
		setRefreshing(true);
		try {
			await app.api.refreshEpg();
			app.toast(t('TV-Programm wird aktualisiert'), 'ok');
			epg.reload();
		} catch (e: any) {
			app.toast(e.message, 'error');
		}
		setRefreshing(false);
	};

	return (
		<Group id="set-epg" className="sbody">
			<SectionLoad state={epg}>
				{(e) => (
					<>
						<SGroup title={t('Quellen')}>
							<Toggle id="epg-dvb" icon={Satellite} label={t('Aus dem Sendesignal (EIT)')} hint={t('jetzt/danach und bis zu 7 Tage, je nach Sender')} value={e.sources.dvb} onChange={(dvb) => epg.patch({ sources: { ...e.sources, dvb } })} autoFocus />
							<Toggle id="epg-xmltv" icon={Globe} label={t('XMLTV aus dem Netz')} hint={t('für IPTV und Sender ohne eigene Daten; Zuordnung über tvg-id')} value={e.sources.xmltv} onChange={(xmltv) => epg.patch({ sources: { ...e.sources, xmltv } })} />
						</SGroup>

						{e.sources.xmltv && (
							<SGroup title={t('XMLTV-Adressen')} note={t('Adressen aus Playlists (url-tvg) kommen automatisch dazu. .xml und .xml.gz werden gelesen.')}>
								{e.xmltvUrls.map((u) => (
									<Row key={u} id={`xmltv-${u}`} icon={Link} label={<span className="clip">{u}</span>} hint={t('OK zum Entfernen')} onOk={() => setRemoving(u)} />
								))}
								<TextField id="xmltv-add" icon={Plus} label={t('Adresse hinzufügen')} kind="url" value="" placeholder="https://…/epg.xml.gz" onChange={(v) => /^https?:\/\/./.test(v) ? epg.patch({ xmltvUrls: [...e.xmltvUrls, v] }) : v && app.toast(t('Die Adresse muss mit http:// oder https:// beginnen'), 'error')} />
							</SGroup>
						)}

						<SGroup title={t('Aktualisierung')}>
							<Select id="epg-days" icon={CalendarDays} label={t('Tage im Voraus')} value={e.days} options={[1, 3, 7, 10, 14].map((d) => ({ value: d, label: d === 1 ? t('1 Tag') : t('{n} Tage', { n: d }) }))} onChange={(days) => epg.patch({ days })} />
							<Select id="epg-every" icon={Clock} label={t('Automatisch laden')} value={e.updateHours} options={[3, 6, 12, 24].map((h) => ({ value: h, label: t('alle {n} Stunden', { n: h }) }))} onChange={(updateHours) => epg.patch({ updateHours })} />
							<Row id="epg-now" icon={RefreshCw} label={t('Jetzt aktualisieren')} hint={e.updated ? t('zuletzt {when}', { when: `${dayLabel(e.updated)} ${hhmm(e.updated)}` }) : e.scan?.total ? t('erster Durchlauf: {n} von {total} Transpondern', { n: e.scan.visited, total: e.scan.total }) : t('noch nie')} disabled={refreshing} onOk={refresh} />
						</SGroup>
					</>
				)}
			</SectionLoad>

			<SectionLoad state={sys}>
				{(s) => (
					<SGroup title={t('Zeit')}>
						<Select id="epg-tz" icon={Globe} label={t('Zeitzone')} value={s.timezone} options={ZONES.map((z) => ({ value: z, label: z.replace('_', ' ') }))} onChange={(timezone) => sys.patch({ timezone })} />
					</SGroup>
				)}
			</SectionLoad>

			{removing && epg.data && (
				<Confirm
					title={t('Adresse entfernen?')}
					text={removing}
					confirm={t('Entfernen')}
					danger
					onCancel={() => setRemoving(null)}
					onConfirm={() => {
						epg.patch({ xmltvUrls: epg.data!.xmltvUrls.filter((u) => u !== removing) });
						setRemoving(null);
					}}
				/>
			)}
		</Group>
	);
}
