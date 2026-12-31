/* Tuner-Sharing (screens/settings/TunerShare.tsx): offer this box's tuners,
 * use the other boxes', pair with them (the other box shows a PIN on its
 * TV), revoke boxes that use this one. */
import { useEffect, useState } from 'react';
import type { TunerShareStatus } from '../../api/types';
import { t } from '../../lib/i18n';
import { boxHint, boxLabel, boxState, clientHint } from '../../screens/settings/TunerShare';
import { Card, Field, Loading, TextField, ToggleField, useLoad, type SP } from './common';

const STATE: Record<string, string> = { idle: 'frei', live: 'Live-TV', recording: 'nimmt auf', pip: 'zeigt Bild im Bild', epg: 'liest EPG', scan: 'Suchlauf', shared: 'an andere Box verliehen', off: 'aus' };

export function TunerShareSection({ api, notify, fail }: SP) {
	const st = useLoad(() => api.tunerShare(), [api]);
	const [pins, setPins] = useState<Record<string, string>>({});
	useEffect(() => api.subscribe((e) => e.type === 'tunershare' && st.reload()), [api]); // eslint-disable-line react-hooks/exhaustive-deps
	const s = st.data;
	if (!s) return <Loading data={s} />;
	const run = (f: () => Promise<TunerShareStatus | void>, ok?: string) =>
		f().then((v) => {
			if (v) st.set(v);
			else st.reload();
			if (ok) notify(ok);
		}, fail);
	return (
		<>
			<Card title={t('Diese Box')} note={t('Eigene Tuner haben immer Vorrang: der Tuner einer anderen Box wird nur genommen, wenn keiner dieser Box den Sender empfängt oder alle belegt sind. Was die andere Box selbst braucht, nimmt sie sich zurück.')}>
				<ToggleField label={t('Tuner freigeben')} hint={t('gekoppelte Boxen dürfen freie Tuner dieser Box nutzen')} value={s.share} onChange={(share) => run(() => api.setTunerShare({ share }))} />
				<ToggleField label={t('Tuner anderer Boxen nutzen')} hint={s.vtuner ? t('wenn kein eigener Tuner passt') : t('der Treiber dieser Box hat keine virtuellen Tuner')} value={s.use && s.vtuner} disabled={!s.vtuner} onChange={(use) => run(() => api.setTunerShare({ use }))} />
				<TextField label={t('Name im Heimnetz')} value={s.name} onChange={(name) => name.trim() && run(() => api.setTunerShare({ name: name.trim() }))} />
				{s.share &&
					s.tuners.map((x) => (
						<ToggleField
							key={x.tuner}
							label={x.name}
							hint={t('freigegeben') + ' · ' + t(STATE[x.state] ?? x.state)}
							value={x.offered}
							onChange={(on) => run(() => api.setTunerShare({ offer: s.tuners.filter((y) => (y.tuner === x.tuner ? on : y.offered)).map((y) => y.tuner) }))}
						/>
					))}
			</Card>
			<Card title={t('Boxen im Heimnetz')} note={s.boxes.length ? t('<- ihre Tuner sind hier nutzbar, -> eigene Tuner sind für sie freigegeben') : t('Noch keine andere evo-Box gefunden. Die Boxen melden sich alle 5 Sekunden im Heimnetz.')} wide>
				{s.boxes.map((b) => (
					<Field key={b.id} label={b.online ? boxLabel(b) : <span className="dim">{boxLabel(b)}</span>} hint={boxHint(b) + ' · ' + boxState(b)}>
						{b.paired ? (
							<div className="wi-row">
								<label>
									<input type="checkbox" checked={b.use} onChange={(e) => run(() => api.useBox(b.id, e.target.checked))} /> {t('Tuner nutzen')}
								</label>
								<button className="small danger" onClick={() => confirm(t('Kopplung lösen?')) && run(() => api.forgetBox(b.id), t('Kopplung gelöst'))}>
									{t('Kopplung lösen')}
								</button>
							</div>
						) : b.pinWanted ? (
							<div className="wi-row">
								<input className="wi-input" style={{ width: '8em' }} inputMode="numeric" maxLength={6} placeholder="PIN" value={pins[b.id] ?? ''} onChange={(e) => setPins({ ...pins, [b.id]: e.target.value.replace(/\D/g, '') })} />
								<button onClick={() => run(() => api.pairPin(b.id, pins[b.id] ?? ''), t('Gekoppelt mit {name}', { name: b.name }))}>{t('Koppeln')}</button>
							</div>
						) : (
							<button disabled={!b.online} onClick={() => run(() => api.pairBox(b.id), t('{name} zeigt jetzt eine PIN auf dem Fernseher', { name: b.name }))}>
								{t('Koppeln')}
							</button>
						)}
						{b.client && (
							<button className="small danger" title={t('sie darf die Tuner dieser Box dann nicht mehr nutzen')} onClick={() => confirm(t('Zugang entziehen?')) && run(() => api.revokeClient(b.id))}>
								{t('Zugang entziehen')}
							</button>
						)}
					</Field>
				))}
			</Card>
			{(s.clients.some((c) => c.tuners.length) || s.pairRequests.length > 0) && (
				<Card title={t('Verliehene Tuner')} note={s.pairRequests.length ? t('Kopplungsanfrage von {names}: die PIN steht als Nachricht auf dem Fernseher.', { names: s.pairRequests.map((r) => r.name).join(', ') }) : undefined}>
					{s.clients.filter((c) => c.tuners.length).map((c) => (
						<Field key={c.id} label={boxLabel(c)} hint={clientHint(c)}>
							{null}
						</Field>
					))}
				</Card>
			)}
		</>
	);
}
