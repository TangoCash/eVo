/* Entschlüsselung (screens/settings/Decryption.tsx): softcams (start, stop,
 * the active one) and the CI slots. */
import type { CiSlot, Softcam } from '../../api/types';
import { t } from '../../lib/i18n';
import { Card, Loading, useLoad, type SP } from './common';

function camState(c: Softcam): { text: string; cls: string } {
	if (!c.running) return { text: t('gestoppt'), cls: '' };
	if (!c.connected) return { text: t('läuft, nicht verbunden'), cls: 'err' };
	return { text: t('läuft'), cls: 'ok' };
}

export function DecryptionSection({ api, notify, fail, has }: SP) {
	const cams = useLoad<Softcam[]>(() => api.softcams(), [api]);
	const ci = useLoad<CiSlot[]>(() => api.ciSlots(), [api]);
	const run = (c: Softcam, action: 'start' | 'stop' | 'restart' | 'activate', done: string) => api.softcam(c.id, action).then((l) => (cams.set(l), notify(`${c.name}: ${done}`)), fail);
	return (
		<>
			{has('softcam') && (
				<Card title="Softcams" wide note={t('Der aktive Softcam startet mit der Box; es läuft immer nur einer.')}>
					{!cams.data ? (
						<Loading data={cams.data} />
					) : cams.data.length === 0 ? (
						<p className="dim">{t('Kein Softcam installiert')} · {t('Softcams kommen als Paket, z. B. oscam')}</p>
					) : (
						<ul className="wi-set-list">
							{cams.data.map((c) => {
								const s = camState(c);
								return (
									<li key={c.id}>
										<span className="grow">
											<b>{c.name}</b>
											<span className="dim">{[c.version && ` · Version ${c.version}`, c.active && ` · ${t('aktiv')}`].filter(Boolean).join('')}</span>
											{c.webif && (
												<>
													{' · '}
													<a className="wi-link" href={c.webif} target="_blank" rel="noreferrer">
														{t('Weboberfläche')}
													</a>
												</>
											)}
										</span>
										<span className={'wi-badge ' + s.cls}>{s.text}</span>
										{!c.active && (
											<button className="small" onClick={() => run(c, 'activate', t('ist jetzt aktiv'))}>
												{t('Aktivieren')}
											</button>
										)}
										{c.running ? (
											<>
												<button className="small" onClick={() => run(c, 'restart', t('neu gestartet'))}>
													{t('Neu starten')}
												</button>
												<button className="small danger" onClick={() => run(c, 'stop', t('gestoppt'))}>
													{t('Stoppen')}
												</button>
											</>
										) : (
											<button className="small" onClick={() => run(c, 'start', t('gestartet'))}>
												{t('Starten')}
											</button>
										)}
									</li>
								);
							})}
						</ul>
					)}
				</Card>
			)}
			{has('ci') && (
				<Card title={t('CI-Module')}>
					{!ci.data ? (
						<Loading data={ci.data} />
					) : (
						<ul className="wi-set-list">
							{ci.data.map((s) => (
								<li key={s.slot}>
									<span className="grow">
										{t('Schacht {n}', { n: s.slot + 1 })}
										<span className="dim"> · {s.present ? s.name ?? t('Modul steckt') : t('leer')}</span>
									</span>
									{s.present && <span className={'wi-badge ' + (s.ready ? 'ok' : '')}>{s.ready ? (s.ciPlus ? t('CI+ bereit') : t('bereit')) : t('startet…')}</span>}
								</li>
							))}
						</ul>
					)}
				</Card>
			)}
		</>
	);
}
