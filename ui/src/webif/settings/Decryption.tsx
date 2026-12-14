/* Entschlüsselung (screens/settings/Decryption.tsx): softcams (start, stop,
 * the active one) and the CI slots (the CAM's menu, what it descrambles). */
import { useEffect, useState } from 'react';
import type { CiSettings, CiSlot, Softcam } from '../../api/types';
import { t } from '../../lib/i18n';
import { Card, Loading, Modal, SelectField, useLoad, type SP } from './common';

function camState(c: Softcam): { text: string; cls: string } {
	if (!c.running) return { text: t('gestoppt'), cls: '' };
	if (!c.connected) return { text: t('läuft, nicht verbunden'), cls: 'err' };
	return { text: t('läuft'), cls: 'ok' };
}

export function DecryptionSection({ api, notify, fail, has }: SP) {
	const cams = useLoad<Softcam[]>(() => api.softcams(), [api]);
	const ci = useLoad<CiSlot[]>(() => api.ciSlots(), [api]);
	const ciSet = useLoad<CiSettings | null>(() => (has('ci') ? api.ciSettings() : Promise.resolve(null)), [api]);
	// the CAM's state and menus as they change (a menu it opens by itself too)
	useEffect(() => api.subscribe((e) => e.type === 'ci' && ci.set(e.slots)), [api]); // eslint-disable-line react-hooks/exhaustive-deps
	const menuSlot = ci.data?.find((s) => s.mmi);
	const ciDo = (p: Promise<CiSlot[]>) => p.then(ci.set, fail);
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
				<Card title={t('CI-Module')} note={t('CI+ wird nicht unterstützt.')}>
					{!ci.data ? (
						<Loading data={ci.data} />
					) : (
						<ul className="wi-set-list">
							{ci.data.map((s) => (
								<li key={s.slot}>
									<span className="grow">
										{t('Schacht {n}', { n: s.slot + 1 })}
										<span className="dim">
											{' · '}
											{s.present ? s.name ?? t('Modul steckt') : t('leer')}
											{s.caids?.length ? ` · ${t('CA-Systeme {list}', { list: s.caids.join(', ') })}` : ''}
											{s.routed ? ` · ${t('entschlüsselt den laufenden Sender')}` : ''}
										</span>
									</span>
									{s.present && <span className={'wi-badge ' + (s.ready ? 'ok' : '')}>{s.ready ? (s.ciPlus ? t('CI+ bereit') : t('bereit')) : t('startet…')}</span>}
									{s.ready && (
										<button className="small" onClick={() => ciDo(api.ciAction(s.slot, 'menu'))}>
											{t('Menü')}
										</button>
									)}
									{s.present && (
										<button className="small" onClick={() => ciDo(api.ciAction(s.slot, 'reset'))}>
											{t('Zurücksetzen')}
										</button>
									)}
								</li>
							))}
						</ul>
					)}
					{ciSet.data && (
						<SelectField
							label={t('Entschlüsseln mit dem CI-Modul')}
							value={ciSet.data.mode}
							options={[
								{ value: 'auto', label: t('Sender mit seinen CA-Systemen') },
								{ value: 'always', label: t('alle verschlüsselten Sender') },
								{ value: 'off', label: t('nie') },
							]}
							onChange={(mode: CiSettings['mode']) => api.setCiSettings({ mode }).then((x) => (ciSet.set(x), notify(t('Gespeichert'))), fail)}
						/>
					)}
				</Card>
			)}
			{menuSlot?.mmi && <CiMenuModal slot={menuSlot} ciDo={ciDo} api={api} />}
		</>
	);
}

/* the CAM's menu, list or question (EN 50221 MMI) */
function CiMenuModal({ slot: s, ciDo, api }: { slot: CiSlot; ciDo: (p: Promise<CiSlot[]>) => void; api: SP['api'] }) {
	const [text, setText] = useState('');
	const m = s.mmi!;
	if (m.type === 'enquiry')
		return (
			<Modal
				title={s.name ?? t('CI-Modul')}
				onClose={() => ciDo(api.ciEnquiry(s.slot, null))}
				footer={
					<>
						<button onClick={() => ciDo(api.ciEnquiry(s.slot, null))}>{t('Abbrechen')}</button>
						<button className="primary" onClick={() => ciDo(api.ciEnquiry(s.slot, text))}>
							OK
						</button>
					</>
				}
			>
				<p>{m.text}</p>
				<input type={m.blind ? 'password' : 'text'} value={text} maxLength={m.length || undefined} autoFocus onChange={(e) => setText(e.target.value)} />
			</Modal>
		);
	return (
		<Modal
			title={m.title || s.name || t('CI-Modul')}
			onClose={() => ciDo(api.ciAction(s.slot, 'close'))}
			footer={
				<>
					<button onClick={() => ciDo(api.ciAnswer(s.slot, 0))}>{m.type === 'list' ? 'OK' : t('Zurück')}</button>
					<button onClick={() => ciDo(api.ciAction(s.slot, 'close'))}>{t('Schließen')}</button>
				</>
			}
		>
			{m.subtitle && <p className="dim">{m.subtitle}</p>}
			{m.type === 'menu' ? (
				<ul className="wi-set-list">
					{m.items.map((it, i) => (
						<li key={`${i}-${it}`}>
							<button className="grow" onClick={() => ciDo(api.ciAnswer(s.slot, i + 1))}>
								{it}
							</button>
						</li>
					))}
				</ul>
			) : (
				m.items.map((it, i) => <p key={`${i}-${it}`}>{it}</p>)
			)}
			{m.bottom && <p className="dim">{m.bottom}</p>}
		</Modal>
	);
}
