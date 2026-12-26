/* waipu.tv (screens/settings/Waipu.tsx): login with a code or user and
 * password, channel list, Widevine device file, guide. */
import { useEffect, useState } from 'react';
import type { WaipuStatus } from '../../api/types';
import { hhmm } from '../../lib/format';
import { t } from '../../lib/i18n';
import { OTHER, channelsText, epgText, loginText, wvHint, wvOptions } from '../../screens/settings/Waipu';
import { Card, Field, Loading, SelectField, TextField, ToggleField, useLoad, type SP } from './common';

export function WaipuSection({ api, fail }: SP) {
	const st = useLoad(() => api.waipu(), [api]);
	const [user, setUser] = useState('');
	const [password, setPassword] = useState('');
	const [path, setPath] = useState(false);
	useEffect(() => api.subscribe((e) => e.type === 'waiputv' && st.reload()), [api]); // eslint-disable-line react-hooks/exhaustive-deps
	const s = st.data;
	if (!s) return <Loading data={s} />;
	const run = (f: () => Promise<WaipuStatus>) => f().then((v) => st.set(v), fail);
	return (
		<>
			<Card title={t('Anmeldung')}>
				<Field label={t('Mit Code anmelden')} hint={s.pairing ? `${t('Wartet auf die Bestätigung …')} · ${t('gültig bis {time}', { time: hhmm(s.pairing.expires) })}` : loginText(s)}>
					{s.pairing ? (
						<div className="wi-row">
							<a href={[s.pairing.link, s.pairing.url].find((u) => u?.startsWith('https://'))} target="_blank" rel="noreferrer" style={{ color: 'inherit' }}>
								{s.pairing.url}
							</a>
							<b style={{ whiteSpace: 'nowrap', fontSize: '1.3em' }}>{s.pairing.code}</b>
							<button className="small" onClick={() => run(() => api.waipuCancelLogin())}>
								{t('Abbrechen')}
							</button>
						</div>
					) : (
						<button onClick={() => run(() => api.waipuLogin())}>{t('Mit Code anmelden')}</button>
					)}
				</Field>
				<Field label={t('Benutzer (E-Mail)')} hint={t('nur ohne Code-Anmeldung nötig')}>
					<input className="wi-input" autoComplete="off" value={user} placeholder={s.hasUser ? t('gespeichert') : t('nicht gesetzt')} onChange={(e) => setUser(e.target.value)} />
				</Field>
				<Field label={t('waipu.tv-Passwort')}>
					<input className="wi-input" type="password" autoComplete="new-password" value={password} placeholder={s.hasPassword ? t('gespeichert') : t('nicht gesetzt')} onChange={(e) => setPassword(e.target.value)} />
					<button
						className="small"
						disabled={!user.trim() && !password}
						onClick={() =>
							run(() => api.setWaipu({ ...(user.trim() ? { user: user.trim() } : {}), ...(password ? { password } : {}) })).then(() => {
								setUser('');
								setPassword('');
							})
						}
					>
						{t('Speichern')}
					</button>
				</Field>
				{(s.loggedIn || s.hasUser || s.hasPassword) && (
					<Field label={t('Von waipu.tv abmelden')}>
						<button className="small danger" onClick={() => confirm(`${t('Von waipu.tv abmelden?')} ${t('Anmeldung, Sender und TV-Programm von waipu.tv werden von der Box gelöscht.')}`) && run(() => api.waipuSignOut())}>
							{t('Abmelden')}
						</button>
					</Field>
				)}
			</Card>
			<Card title={t('Sender und DRM')} note={t('Sender von waipu.tv lassen sich nur ansehen, nicht aufnehmen.')}>
				<Field label={t('Senderliste aktualisieren')} hint={channelsText(s)}>
					<button disabled={!!s.busy || (!s.loggedIn && !s.hasUser)} onClick={() => run(() => api.waipuRefresh('channels'))}>
						{t('Aktualisieren')}
					</button>
				</Field>
				<SelectField label={t('Widevine-Datei (.wvd)')} hint={wvHint(s)} value={s.wvDevice} options={wvOptions(s)} onChange={(v) => (v === OTHER ? setPath(true) : (setPath(false), run(() => api.setWaipu({ wvDevice: v }))))} />
				{path && <TextField label={t('Pfad der Widevine-Datei')} value={s.wvDevice || '/var/tuxbox/evo/waiputv/'} onChange={(v) => run(() => api.setWaipu({ wvDevice: v.trim() })).then(() => setPath(false))} />}
			</Card>
			<Card title={t('TV-Programm')}>
				<ToggleField label={t('TV-Programm laden')} hint={t('einmal täglich von waipu.tv')} value={s.epg} onChange={(epg) => run(() => api.setWaipu({ epg }))} />
				<ToggleField label={t('Nur Favoriten')} hint={t('8 Tage statt 4 Tage für alle Sender')} value={s.favoritesOnly} disabled={!s.epg} onChange={(favoritesOnly) => run(() => api.setWaipu({ favoritesOnly }))} />
				<ToggleField label={t('Ausführliche Texte')} hint={t('eine Abfrage je Sendung, dauert deutlich länger')} value={s.epgDetails} disabled={!s.epg} onChange={(epgDetails) => run(() => api.setWaipu({ epgDetails }))} />
				<Field label={t('TV-Programm jetzt laden')} hint={epgText(s)}>
					<button disabled={!!s.busy || !s.epg || !s.channels} onClick={() => run(() => api.waipuRefresh('epg'))}>
						{t('Aktualisieren')}
					</button>
				</Field>
			</Card>
		</>
	);
}
