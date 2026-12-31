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

/** "name (neutrino)"; evo is not named (neutrino's menu: the other way round) */
export function boxLabel(b: { name: string; system?: string }) {
	return b.system && b.system !== 'evo' ? `${b.name} (${b.system})` : b.name;
}

/** a box that is not heard: off, or on with its other system (or a new id) */
function offlineText(b: { system?: string; running?: string }) {
	if (!b.running) return t('nicht im Netz');
	return b.running === b.system ? t('läuft gerade mit neuer Kennung') : t('läuft gerade mit {system}', { system: b.running });
}

/** a box that uses this one now: its address and the tuners it has */
export function clientHint(c: TunerShareStatus['clients'][number]) {
	return [c.address, t('nutzt Tuner {list}', { list: c.tuners.map((n) => String.fromCharCode(65 + n)).join(', ') })].filter(Boolean).join(' · ');
}

export function boxHint(b: TunerShareBox) {
	if (!b.online) return [b.address, offlineText(b)].filter(Boolean).join(' · ');
	const parts = [b.model, b.address].filter(Boolean) as string[];
	if (b.compatible === false) return [...parts, b.update === 'this' ? t('diese Box braucht ein Update') : t('{name} braucht ein Update', { name: b.name })].join(' · ');
	const n = b.tuners?.length ?? 0;
	parts.push(b.share ? (n === 1 ? t('1 Tuner freigegeben') : t('{n} Tuner freigegeben', { n })) : t('gibt keine Tuner frei'));
	const used = b.tuners?.filter((x) => x.inUse).length ?? 0;
	if (used) parts.push(t('{n} in Benutzung', { n: used }));
	return parts.join(' · ');
}

/** a pairing has a direction: the arrow is the way the tuners go, "<-" to
 *  this box (as in neutrino's menu, whose font has no arrows) */
export function boxState(b: TunerShareBox) {
	if (!b.paired && !b.client) return t('nicht gekoppelt');
	return t('gekoppelt') + (!b.client ? ' <-' : !b.paired ? ' ->' : ' <->');
}

export function TunerShareSettings() {
	const app = useApp();
	const st = useAsync(() => app.api.tunerShare(), [app.api]);
	const [box, setBox] = useState<TunerShareBox | null>(null);
	const [pinFor, setPinFor] = useState<TunerShareBox | null>(null);
	const [revoke, setRevoke] = useState<TunerShareBox | null>(null);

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

						<SGroup title={t('Boxen im Heimnetz')} note={s.boxes.length ? t('<- ihre Tuner sind hier nutzbar, -> eigene Tuner sind für sie freigegeben') : t('Noch keine andere evo-Box gefunden. Die Boxen melden sich alle 5 Sekunden im Heimnetz.')}>
							{s.boxes.map((b) => (
								<Row
									key={b.id}
									id={`ts-box-${b.id}`}
									icon={MonitorSmartphone}
									label={b.online ? boxLabel(b) : <span className="dim">{boxLabel(b)}</span>}
									hint={boxHint(b)}
									value={<Badge kind={b.paired && b.online ? 'ok' : 'plain'}>{!b.paired && b.pinWanted ? t('PIN eingeben') : boxState(b)}</Badge>}
									chevron
									onOk={() => (!b.paired && b.pinWanted ? setPinFor(b) : b.paired || b.client ? setBox(b) : b.online ? pair(b) : app.toast(t('Die Box ist nicht im Netz'), 'error'))}
								/>
							))}
						</SGroup>

						{(s.clients.some((c) => c.tuners.length) || s.pairRequests.length > 0) && (
							<SGroup title={t('Verliehene Tuner')} note={s.pairRequests.length ? t('Kopplungsanfrage von {names}: die PIN steht als Nachricht auf dem Fernseher.', { names: s.pairRequests.map((r) => r.name).join(', ') }) : undefined}>
								{s.clients.filter((c) => c.tuners.length).map((c) => (
									<Row
										key={c.id}
										id={`ts-client-${c.id}`}
										icon={Link2}
										label={boxLabel(c)}
										hint={clientHint(c)}
										chevron
										onOk={() => setBox(s.boxes.find((b) => b.id === c.id) ?? null)}
									/>
								))}
							</SGroup>
						)}
					</>
				)}
			</SectionLoad>

			{box && (
				<Dialog title={boxLabel(box)} onClose={() => setBox(null)} narrow help="settings/tunershare/box">
					<Group id="ts-box-dlg">
						{box.paired ? (
							<Toggle id="ts-box-use" icon={Network} label={t('Tuner dieser Box nutzen')} hint={boxHint(box)} value={box.use} autoFocus onChange={(use) => run(() => app.api.useBox(box.id, use)).then(() => setBox({ ...box, use }))} />
						) : (
							<Row
								id="ts-box-pair"
								icon={Link2}
								label={t('Koppeln')}
								hint={boxHint(box)}
								autoFocus
								onOk={() => {
									if (!box.online) return app.toast(t('Die Box ist nicht im Netz'), 'error');
									setBox(null);
									pair(box);
								}}
							/>
						)}
						{box.paired && <Row id="ts-box-forget" icon={Link2Off} label={t('Kopplung lösen')} hint={t('neu koppeln braucht wieder die PIN')} onOk={() => run(() => app.api.forgetBox(box.id), t('Kopplung gelöst')).then(() => setBox(null))} />}
						{box.client && (
							<Row
								id="ts-box-revoke"
								icon={Link2Off}
								label={t('Zugang entziehen')}
								hint={t('sie darf die Tuner dieser Box dann nicht mehr nutzen')}
								onOk={() => {
									setBox(null);
									setRevoke(box);
								}}
							/>
						)}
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
					text={t('{name} kann die Tuner dieser Box nicht mehr nutzen, bis sie neu gekoppelt wird.', { name: boxLabel(revoke) })}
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
