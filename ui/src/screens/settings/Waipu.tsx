/* waipu.tv: log in (with a code confirmed on a phone, or user and
 * password), channel list, Widevine device file, guide. */
import { useEffect, useState } from 'react';
import { CalendarClock, FileKey2, FileText, KeyRound, ListRestart, LogOut, RefreshCw, Smartphone, Star, User } from 'lucide-react';
import type { WaipuStatus } from '../../api/types';
import { useApp } from '../../lib/store';
import { useAsync } from '../../lib/hooks';
import { hhmm, shortDate } from '../../lib/format';
import { Row, Select, Toggle } from '../../components/controls';
import { Group } from '../../components/Nav';
import { Confirm, Dialog } from '../../components/Dialog';
import { Keyboard } from '../../components/Keyboard';
import { QrCode } from '../../components/QrCode';
import { SGroup, SecretField, SectionLoad } from './common';
import { t } from '../../lib/i18n';

const when = (at: number) => `${shortDate(at)} ${hhmm(at)}`;
const loading = (s: WaipuStatus) => (s.total ? t('wird geladen: {a} von {b} Sendern', { a: s.done ?? 0, b: s.total }) : t('wird geladen …'));

export function loginText(s: WaipuStatus) {
	if (s.loginError) return s.loginError;
	if (!s.loggedIn) return t('nicht angemeldet');
	return s.subscription ? t('angemeldet · {abo}', { abo: s.subscription }) : t('angemeldet');
}

export function channelsText(s: WaipuStatus) {
	if (s.busy === 'channels') return loading(s);
	return s.channelsError ?? (s.updated ? t('{n} Sender, {f} Favoriten · {time}', { n: s.channels, f: s.favorites, time: when(s.updated) }) : t('noch nicht geladen'));
}

export function epgText(s: WaipuStatus) {
	if (s.busy === 'epg') return loading(s);
	return s.epgError ?? (s.epgUpdated ? when(s.epgUpdated) : t('noch nicht geladen'));
}

export function wvHint(s: WaipuStatus) {
	if (s.wvDevice && !s.wvDeviceOk) return t('Datei nicht gefunden');
	if (s.cdm) return t('nicht nötig, das Widevine-Modul ist da');
	return s.wvDevice ? undefined : t('ohne sie keine Wiedergabe');
}

export const OTHER = '…';
/** the files found on the box, the one set, none, another path */
export function wvOptions(s: WaipuStatus) {
	const files = s.wvDevice && !s.wvDevices.includes(s.wvDevice) ? [s.wvDevice, ...s.wvDevices] : s.wvDevices;
	return [{ value: '', label: t('keine') }, ...files.map((f) => ({ value: f, label: f.slice(f.lastIndexOf('/') + 1) })), { value: OTHER, label: t('anderer Pfad …') }];
}

export function WaipuSettings() {
	const app = useApp();
	const st = useAsync(() => app.api.waipu(), [app.api]);
	const [path, setPath] = useState(false);
	const [signOut, setSignOut] = useState(false);

	useEffect(() => app.api.subscribe((e) => e.type === 'waiputv' && st.reload()), [app.api]); // eslint-disable-line react-hooks/exhaustive-deps

	const run = (f: () => Promise<WaipuStatus>) =>
		f().then(
			(s) => st.set(s),
			(e) => app.toast(e.message, 'error'),
		);

	return (
		<Group id="set-waiputv" className="sbody">
			<SectionLoad state={st}>
				{(s) => (
					<>
						<SGroup title={t('Anmeldung')}>
							<Row id="wt-login" icon={Smartphone} label={t('Mit Code anmelden')} hint={t('am Handy oder PC bestätigen, auf der Box wird nichts eingetippt')} value={loginText(s)} chevron autoFocus onOk={() => run(() => app.api.waipuLogin())} />
							<SecretField id="wt-user" icon={User} label={t('Benutzer (E-Mail)')} hint={t('nur ohne Code-Anmeldung nötig')} isSet={s.hasUser} onSet={(user) => run(() => app.api.setWaipu({ user }))} onClear={() => run(() => app.api.setWaipu({ user: '' }))} />
							<SecretField id="wt-pass" icon={KeyRound} label={t('waipu.tv-Passwort')} hint={t('nur ohne Code-Anmeldung nötig')} isSet={s.hasPassword} onSet={(password) => run(() => app.api.setWaipu({ password }))} onClear={() => run(() => app.api.setWaipu({ password: '' }))} />
							{(s.loggedIn || s.hasUser || s.hasPassword) && <Row id="wt-logout" icon={LogOut} label={t('Von waipu.tv abmelden')} onOk={() => setSignOut(true)} />}
						</SGroup>

						<SGroup title={t('Sender und DRM')} note={t('Sender von waipu.tv lassen sich nur ansehen, nicht aufnehmen.')}>
							<Row id="wt-channels" icon={ListRestart} label={t('Senderliste aktualisieren')} hint={channelsText(s)} disabled={!s.loggedIn && !s.hasUser} onOk={() => run(() => app.api.waipuRefresh('channels'))} />
							<Select id="wt-wvd" icon={FileKey2} label={t('Widevine-Datei (.wvd)')} hint={wvHint(s)} value={s.wvDevice} options={wvOptions(s)} onChange={(v) => (v === OTHER ? setPath(true) : run(() => app.api.setWaipu({ wvDevice: v })))} />
						</SGroup>

						<SGroup title={t('TV-Programm')}>
							<Toggle id="wt-epg" icon={CalendarClock} label={t('TV-Programm laden')} hint={t('einmal täglich von waipu.tv')} value={s.epg} onChange={(epg) => run(() => app.api.setWaipu({ epg }))} />
							<Toggle id="wt-fav" icon={Star} label={t('Nur Favoriten')} hint={t('8 Tage statt 4 Tage für alle Sender')} value={s.favoritesOnly} disabled={!s.epg} onChange={(favoritesOnly) => run(() => app.api.setWaipu({ favoritesOnly }))} />
							<Toggle id="wt-details" icon={FileText} label={t('Ausführliche Texte')} hint={t('eine Abfrage je Sendung, dauert deutlich länger')} value={s.epgDetails} disabled={!s.epg} onChange={(epgDetails) => run(() => app.api.setWaipu({ epgDetails }))} />
							<Row id="wt-epg-now" icon={RefreshCw} label={t('TV-Programm jetzt laden')} hint={epgText(s)} disabled={!s.epg || !s.channels} onOk={() => run(() => app.api.waipuRefresh('epg'))} />
						</SGroup>

						{s.pairing && (
							<Dialog title={t('Bei waipu.tv anmelden')} onClose={() => run(() => app.api.waipuCancelLogin())} narrow help="settings/waiputv">
								{s.pairing.link && (
									<div className="wt-qr">
										<QrCode text={s.pairing.link} />
									</div>
								)}
								<p>{s.pairing.link ? t('Mit der Kamera des Handys scannen oder die Adresse auf Handy oder PC öffnen und den Code eingeben. Die Box meldet sich dann von selbst an.') : t('Auf dem Handy oder PC öffnen und diesen Code eingeben. Die Box meldet sich dann von selbst an.')}</p>
								<p className="wt-url">{s.pairing.url.replace(/^https?:\/\//, '')}</p>
								<p className="wt-code">{s.pairing.code}</p>
								<Row id="wt-cancel" label={t('Abbrechen')} hint={`${t('Wartet auf die Bestätigung …')} · ${t('gültig bis {time}', { time: hhmm(s.pairing.expires) })}`} autoFocus onOk={() => run(() => app.api.waipuCancelLogin())} />
							</Dialog>
						)}
						{path && (
							<Keyboard
								title={t('Pfad der Widevine-Datei')}
								value={s.wvDevice || '/var/tuxbox/evo/waiputv/'}
								kind="url"
								onCancel={() => setPath(false)}
								onDone={(v) => {
									setPath(false);
									run(() => app.api.setWaipu({ wvDevice: v.trim() }));
								}}
							/>
						)}
					</>
				)}
			</SectionLoad>
			{signOut && (
				<Confirm
					title={t('Von waipu.tv abmelden?')}
					text={t('Anmeldung, Sender und TV-Programm von waipu.tv werden von der Box gelöscht.')}
					confirm={t('Abmelden')}
					danger
					onCancel={() => setSignOut(false)}
					onConfirm={() => {
						setSignOut(false);
						run(() => app.api.waipuSignOut());
					}}
				/>
			)}
		</Group>
	);
}
