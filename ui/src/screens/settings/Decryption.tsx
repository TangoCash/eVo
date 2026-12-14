/* Entschlüsselung: softcams (OSCam, NCam, … over DVBAPI/camd.socket) and CI
 * slots. evod starts and stops the cams; only one is active, the one evod
 * hands the PMTs to. */
import { useEffect, useState } from 'react';
import { CreditCard, ExternalLink, KeyRound, Play, RotateCw, Square, Star } from 'lucide-react';
import type { CiSettings, CiSlot, Softcam } from '../../api/types';
import { useApp } from '../../lib/store';
import { useAsync } from '../../lib/hooks';
import { Button, Row, Select } from '../../components/controls';
import { Group } from '../../components/Nav';
import { Badge } from '../../components/display';
import { Dialog } from '../../components/Dialog';
import { SGroup, SectionLoad } from './common';
import { t } from '../../lib/i18n';

/** "Schacht 1 · CA-Systeme 0500, 1702 · entschlüsselt gerade" */
function ciHint(s: CiSlot): string {
	if (!s.present) return t('leer');
	const parts = [t('Schacht {n}', { n: s.slot + 1 })];
	if (s.caids?.length) parts.push(t('CA-Systeme {list}', { list: s.caids.join(', ') }));
	if (s.routed) parts.push(t('entschlüsselt den laufenden Sender'));
	else if (!s.ready) parts.push(t('Modul steckt'));
	return parts.join(' · ');
}

function camState(c: Softcam): { text: string; kind: 'ok' | 'warn' | 'plain' } {
	if (!c.running) return { text: t('gestoppt'), kind: 'plain' };
	if (!c.connected) return { text: t('läuft, nicht verbunden'), kind: 'warn' };
	return { text: t('läuft'), kind: 'ok' };
}

export function DecryptionSettings() {
	const app = useApp();
	const cams = useAsync(() => app.api.softcams(), [app.api]);
	const ci = useAsync(() => app.api.ciSlots(), [app.api]);
	const ciSet = useAsync(() => (app.has('ci') ? app.api.ciSettings() : Promise.resolve(null)), [app.api]);
	// the CAM's state follows (ready, what it descrambles)
	useEffect(() => app.api.subscribe((e) => e.type === 'ci' && ci.set(e.slots)), [app.api]); // eslint-disable-line react-hooks/exhaustive-deps
	const [open, setOpen] = useState<Softcam | null>(null);
	const softcam = app.has('softcam');
	const hasCi = app.has('ci');

	return (
		<Group id="set-ca" className="sbody">
			{softcam && (
				<SectionLoad state={cams}>
					{(list) => (
						<SGroup title="Softcams" note={t('Der aktive Softcam bekommt die Sender zum Entschlüsseln. Konfiguriert wird er in seiner eigenen Weboberfläche.')}>
							{list.length ? (
								list.map((c, i) => {
									const s = camState(c);
									return (
										<Row
											key={c.id}
											id={`cam-${c.id}`}
											icon={c.active ? Star : KeyRound}
											label={c.name}
											hint={[c.version && `Version ${c.version}`, c.active && t('aktiv')].filter(Boolean).join(' · ') || undefined}
											value={<Badge kind={s.kind}>{s.text}</Badge>}
											chevron
											autoFocus={i === 0}
											onOk={() => setOpen(c)}
										/>
									);
								})
							) : (
								<Row id="cam-none" icon={KeyRound} label={t('Kein Softcam installiert')} hint={t('Softcams kommen als Paket, z. B. oscam')} disabled />
							)}
						</SGroup>
					)}
				</SectionLoad>
			)}

			{hasCi && (
				<SectionLoad state={ci}>
					{(slots) => (
						<SGroup title={t('CI-Schächte')} note={t('OK auf einem bereiten Modul öffnet sein Menü. CI+ wird nicht unterstützt.')}>
							{slots.map((s: CiSlot, i) => (
								<Row
									key={s.slot}
									id={`ci-${s.slot}`}
									icon={CreditCard}
									label={s.present && s.name ? s.name : t('Schacht {n}', { n: s.slot + 1 })}
									hint={ciHint(s)}
									value={s.present ? <Badge kind={s.ready ? 'ok' : 'warn'}>{s.ready ? (s.ciPlus ? t('CI+ bereit') : t('bereit')) : t('startet…')}</Badge> : undefined}
									chevron={s.ready}
									autoFocus={!softcam && i === 0}
									onOk={s.ready ? () => app.api.ciAction(s.slot, 'menu').then(ci.set, (e) => app.toast(e.message, 'error')) : undefined}
								/>
							))}
							{ciSet.data && (
								<Select
									id="ci-mode"
									label={t('Entschlüsseln mit dem CI-Modul')}
									value={ciSet.data.mode}
									options={[
										{ value: 'auto', label: t('Sender mit seinen CA-Systemen') },
										{ value: 'always', label: t('alle verschlüsselten Sender') },
										{ value: 'off', label: t('nie') },
									]}
									onChange={(mode: CiSettings['mode']) => app.api.setCiSettings({ mode }).then(ciSet.set, (e) => app.toast(e.message, 'error'))}
								/>
							)}
						</SGroup>
					)}
				</SectionLoad>
			)}

			{!softcam && !hasCi && <SGroup note={t('Für die Entschlüsselung ist kein Modul installiert (ca-softcam, ci).')} />}

			{open && (
				<CamDialog
					cam={cams.data?.find((c) => c.id === open.id) ?? open}
					onClose={() => setOpen(null)}
					onChanged={(list) => cams.set(list)}
				/>
			)}
		</Group>
	);
}

function CamDialog({ cam, onClose, onChanged }: { cam: Softcam; onClose: () => void; onChanged: (l: Softcam[]) => void }) {
	const app = useApp();
	const [busy, setBusy] = useState(false);
	const run = async (action: 'start' | 'stop' | 'restart' | 'activate', done: string) => {
		setBusy(true);
		try {
			onChanged(await app.api.softcam(cam.id, action));
			app.toast(`${cam.name} ${done}`, 'ok');
		} catch (e: any) {
			app.toast(e.message, 'error');
		}
		setBusy(false);
	};
	const s = camState(cam);

	return (
		<Dialog
			title={cam.name}
			help="settings/decryption/cam"
			onClose={onClose}
			footer={
				<Button id="cam-close" variant="ghost" onOk={onClose}>
					{t('Schließen')}
				</Button>
			}
		>
			<Group id="cam-actions" className="sdialog">
				<p className="sgroup__note">
					<Badge kind={s.kind}>{s.text}</Badge> {cam.version && `Version ${cam.version}`}
				</p>
				{!cam.active && <Row id="cam-activate" icon={Star} label={t('Als aktiven Softcam verwenden')} hint={t('startet ihn und stoppt den bisherigen')} disabled={busy} autoFocus onOk={() => run('activate', t('ist jetzt aktiv'))} />}
				{cam.running ? (
					<>
						<Row id="cam-restart" icon={RotateCw} label={t('Neu starten')} disabled={busy} autoFocus={cam.active} onOk={() => run('restart', t('neu gestartet'))} />
						<Row id="cam-stop" icon={Square} label={t('Stoppen')} disabled={busy} onOk={() => run('stop', t('gestoppt'))} />
					</>
				) : (
					<Row id="cam-start" icon={Play} label={t('Starten')} disabled={busy} autoFocus={cam.active} onOk={() => run('start', t('gestartet'))} />
				)}
				{cam.webif && <Row id="cam-webif" icon={ExternalLink} label={t('Weboberfläche')} hint={t('im Browser am PC oder Handy öffnen')} value={<span className="num">{cam.webif}</span>} />}
			</Group>
		</Dialog>
	);
}
