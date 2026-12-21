/* Tuner-Sharing: evo boxes in the home network lend each other their
 * tuners. This box offers its tuners (which ones), uses the other boxes'
 * (only when none of its own receives a channel), and pairs with them: the
 * other box shows a PIN on its TV, it is typed in here. */
import { useEffect, useState } from 'react';
import { Link2, Link2Off, MonitorSmartphone, Network, Share2, Tag, Tv } from 'lucide-react';
import type { TunerShareBox, TunerShareStatus } from '../../api/types';
import { useApp } from '../../lib/store';
import { useAsync } from '../../lib/hooks';
import { Row, TextField, Toggle } from '../../components/controls';
import { Group } from '../../components/Nav';
import { Confirm, Dialog } from '../../components/Dialog';
import { Keyboard } from '../../components/Keyboard';
import { Badge } from '../../components/display';
import { SGroup, SectionLoad } from './common';
import { t } from '../../lib/i18n';

const STATE: Record<string, string> = { idle: 'frei', live: 'Live-TV', recording: 'nimmt auf', pip: 'zeigt Bild im Bild', epg: 'liest EPG', scan: 'Suchlauf', shared: 'an andere Box verliehen', off: 'aus' };

/** "name (evo)", "name (neutrino)" */
export function boxLabel(b: { name: string; system?: string }) {
	return b.system ? `${b.name} (${b.system})` : b.name;
}

export function boxHint(b: TunerShareBox) {
	if (!b.online) return t('nicht im Netz');
	const parts = [b.model, b.address].filter(Boolean) as string[];
	if (b.compatible === false) return [...parts, b.update === 'this' ? t('diese Box braucht ein Update') : t('{name} braucht ein Update', { name: b.name })].join(' · ');
	const n = b.tuners?.length ?? 0;
	parts.push(b.share ? (n === 1 ? t('1 Tuner freigegeben') : t('{n} Tuner freigegeben', { n })) : t('gibt keine Tuner frei'));
	const used = b.tuners?.filter((x) => x.inUse).length ?? 0;
	if (used) parts.push(t('{n} in Benutzung', { n: used }));
	return parts.join(' · ');
}

export function TunerShareSettings() {
	const app = useApp();
	const st = useAsync(() => app.api.tunerShare(), [app.api]);
	const [box, setBox] = useState<TunerShareBox | null>(null);
	const [pinFor, setPinFor] = useState<TunerShareBox | null>(null);
	const [revoke, setRevoke] = useState<{ id: string; name: string } | null>(null);

	useEffect(() => app.api.subscribe((e) => e.type === 'tunershare' && st.reload()), [app.api]); // eslint-disable-line react-hooks/exhaustive-deps

	const run = async (f: () => Promise<TunerShareStatus | void>, ok?: string) => {
		try {
			const s = await f();
			if (s) st.set(s);
			else st.reload();
			if (ok) app.toast(ok, 'ok');
			return true;
		} catch (e: any) {
			app.toast(e.message, 'error');
			return false;
		}
	};
	const pair = async (b: TunerShareBox) => {
		if (await run(() => app.api.pairBox(b.id))) setPinFor(b);
	};

	return (
		<Group id="set-tunershare" className="sbody">
			<SectionLoad state={st}>
				{(s) => (
					<>
						<SGroup title={t('Diese Box')} note={t('Eigene Tuner haben immer Vorrang: der Tuner einer anderen Box wird nur genommen, wenn keiner dieser Box den Sender empfängt oder alle belegt sind. Was die andere Box selbst braucht, nimmt sie sich zurück.')}>
							<Toggle id="ts-share" icon={Share2} label={t('Tuner freigeben')} hint={t('gekoppelte Boxen dürfen freie Tuner dieser Box nutzen')} value={s.share} onChange={(share) => run(() => app.api.setTunerShare({ share }))} autoFocus />
							<Toggle id="ts-use" icon={Network} label={t('Tuner anderer Boxen nutzen')} hint={s.vtuner ? t('wenn kein eigener Tuner passt') : t('der Treiber dieser Box hat keine virtuellen Tuner')} value={s.use && s.vtuner} disabled={!s.vtuner} onChange={(use) => run(() => app.api.setTunerShare({ use }))} />
							<TextField id="ts-name" icon={Tag} label={t('Name im Heimnetz')} value={s.name} onChange={(name) => name.trim() && run(() => app.api.setTunerShare({ name: name.trim() }))} />
						</SGroup>

						{s.share && (
							<SGroup title={t('Freigegebene Tuner')}>
								{s.tuners.map((x) => (
									<Toggle
										key={x.tuner}
										id={`ts-offer-${x.tuner}`}
										icon={Tv}
										label={x.name}
										hint={t(STATE[x.state] ?? x.state)}
										value={x.offered}
										onChange={(on) => {
											const offer = s.tuners.filter((y) => (y.tuner === x.tuner ? on : y.offered)).map((y) => y.tuner);
											run(() => app.api.setTunerShare({ offer }));
										}}
									/>
								))}
							</SGroup>
						)}

						<SGroup title={t('Boxen im Heimnetz')} note={s.boxes.length ? undefined : t('Noch keine andere evo-Box gefunden. Die Boxen melden sich alle 5 Sekunden im Heimnetz.')}>
							{s.boxes.map((b) => (
								<Row
									key={b.id}
									id={`ts-box-${b.id}`}
									icon={MonitorSmartphone}
									label={boxLabel(b)}
									hint={boxHint(b)}
									value={<Badge kind={b.paired ? (b.use ? 'ok' : 'plain') : 'plain'}>{b.paired ? (b.use ? t('wird genutzt') : t('gekoppelt')) : b.pinWanted ? t('PIN eingeben') : t('nicht gekoppelt')}</Badge>}
									chevron
									onOk={() => (b.paired ? setBox(b) : b.pinWanted ? setPinFor(b) : b.online ? pair(b) : app.toast(t('Die Box ist nicht im Netz'), 'error'))}
								/>
							))}
						</SGroup>

						{(s.clients.length > 0 || s.pairRequests.length > 0) && (
							<SGroup title={t('Boxen, die diese Box nutzen')} note={s.pairRequests.length ? t('Kopplungsanfrage von {names}: die PIN steht als Nachricht auf dem Fernseher.', { names: s.pairRequests.map((r) => r.name).join(', ') }) : undefined}>
								{s.clients.map((c) => (
									<Row
										key={c.id}
										id={`ts-client-${c.id}`}
										icon={Link2}
										label={boxLabel(c)}
										hint={c.tuners.length ? t('nutzt Tuner {list}', { list: c.tuners.map((n) => String.fromCharCode(65 + n)).join(', ') }) : c.online ? t('im Netz') : t('nicht im Netz')}
										value={<span className="dim">{t('OK: Zugang entziehen')}</span>}
										onOk={() => setRevoke(c)}
									/>
								))}
							</SGroup>
						)}
					</>
				)}
			</SectionLoad>

			{box && (
				<Dialog title={box.name} onClose={() => setBox(null)} narrow help="settings/tunershare/box">
					<Group id="ts-box-dlg">
						<Toggle id="ts-box-use" icon={Network} label={t('Tuner dieser Box nutzen')} hint={boxHint(box)} value={box.use} autoFocus onChange={(use) => run(() => app.api.useBox(box.id, use)).then(() => setBox({ ...box, use }))} />
						<Row id="ts-box-forget" icon={Link2Off} label={t('Kopplung lösen')} hint={t('neu koppeln braucht wieder die PIN')} onOk={() => run(() => app.api.forgetBox(box.id), t('Kopplung gelöst')).then(() => setBox(null))} />
					</Group>
				</Dialog>
			)}
			{pinFor && (
				<Keyboard
					title={t('PIN von {name} (steht auf deren Fernseher)', { name: pinFor.name })}
					value=""
					kind="number"
					onCancel={() => setPinFor(null)}
					onDone={(pin) => {
						const b = pinFor;
						setPinFor(null);
						run(() => app.api.pairPin(b.id, pin.trim()), t('Gekoppelt mit {name}', { name: b.name }));
					}}
				/>
			)}
			{revoke && (
				<Confirm
					title={t('Zugang entziehen?')}
					text={t('{name} kann die Tuner dieser Box nicht mehr nutzen, bis sie neu gekoppelt wird.', { name: revoke.name })}
					confirm={t('Entziehen')}
					danger
					onCancel={() => setRevoke(null)}
					onConfirm={() => {
						const c = revoke;
						setRevoke(null);
						run(() => app.api.revokeClient(c.id));
					}}
				/>
			)}
		</Group>
	);
}
