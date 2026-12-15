/* System: language, operation, network, updates, power. */
import { useEffect, useState } from 'react';
import { ArrowLeftRight, CloudDownload, Globe2, Hash, Info as InfoIcon, Moon, Network, Power, PowerOff, QrCode, RefreshCw, RotateCcw, Timer, Wifi } from 'lucide-react';
import type { NetworkConfig, SystemSettings } from '../../api/types';
import { useApp } from '../../lib/store';
import { useAsync } from '../../lib/hooks';
import { t } from '../../lib/i18n';
import { Button, Row, Select, TextField, Toggle } from '../../components/controls';
import { Group } from '../../components/Nav';
import { Badge, Spinner } from '../../components/display';
import { Confirm, Dialog } from '../../components/Dialog';
import { SGroup, SectionLoad, useSettings } from './common';
import { qrMatrix } from '../../lib/qr';

type PowerAction = 'reboot' | 'restart-ui' | 'standby' | 'shutdown' | 'neutrino' | 'update';

const POWER: Record<PowerAction, { title: string; text: string; confirm: string; done: string }> = {
	standby: { title: 'In Standby schalten?', text: 'Laufende Aufnahmen gehen weiter.', confirm: 'Standby', done: 'Standby' },
	'restart-ui': { title: 'Oberfläche neu starten?', text: 'evod und die Oberfläche starten neu, Aufnahmen laufen weiter.', confirm: 'Neu starten', done: 'Oberfläche startet neu' },
	reboot: { title: 'Receiver neu starten?', text: 'Laufende Aufnahmen werden beendet.', confirm: 'Neu starten', done: 'Receiver startet neu' },
	neutrino: { title: 'Zu Neutrino wechseln?', text: 'evo wird beendet, der Receiver startet ab jetzt Neutrino.', confirm: 'Wechseln', done: 'Neutrino startet' },
	shutdown: { title: 'Receiver ausschalten?', text: 'Laufende Aufnahmen werden beendet, Timer starten ihn nicht mehr.', confirm: 'Ausschalten', done: 'Receiver wird ausgeschaltet' },
	update: { title: 'Update installieren?', text: 'Der Receiver startet danach neu.', confirm: 'Installieren', done: 'Update wird installiert' },
};

export function SystemSettingsSection() {
	const app = useApp();
	const sys = useSettings<SystemSettings>(
		() => app.api.systemSettings(),
		async (p) => {
			const s = await app.api.setSystemSettings(p);
			app.syncSettings(s);
			return s;
		},
		[app.api],
	);
	const info = useAsync(() => app.api.systemInfo(), [app.api]);
	const [netOpen, setNetOpen] = useState(false);
	const [phoneOpen, setPhoneOpen] = useState(false);
	const [ask, setAsk] = useState<PowerAction | null>(null);
	const update = info.data?.update;

	const power = async (a: PowerAction) => {
		setAsk(null);
		try {
			await app.api.system(a);
			app.toast(t(POWER[a].done), 'ok');
		} catch (e: any) {
			app.toast(e.message, 'error');
		}
	};

	return (
		<Group id="set-system" className="sbody">
			<SectionLoad state={sys}>
				{(s) => (
					<SGroup title={t('Bedienung')}>
						<Select
							id="sys-lang"
							icon={Globe2}
							label={t('Sprache')}
							value={s.language}
							options={[
								{ value: 'de', label: 'Deutsch' },
								{ value: 'en', label: 'English' },
							]}
							onChange={(language) => sys.patch({ language })}
							autoFocus
						/>
						<Select id="sys-infobar" icon={InfoIcon} label={t('Infoleiste anzeigen')} value={s.infobarSeconds} options={[3, 5, 8, 10, 0].map((v) => ({ value: v, label: v ? t('{n} Sekunden', { n: v }) : t('bis zur nächsten Taste') }))} onChange={(infobarSeconds) => sys.patch({ infobarSeconds })} />
						<Select id="sys-digits" icon={Hash} label={t('Senderwahl mit Zifferntasten')} hint={t('so lange wird auf die nächste Ziffer gewartet')} value={s.zapDigitsSeconds} options={[1, 2, 3, 4].map((v) => ({ value: v, label: v === 1 ? t('{n} Sekunde', { n: v }) : t('{n} Sekunden', { n: v }) }))} onChange={(zapDigitsSeconds) => sys.patch({ zapDigitsSeconds })} />
					</SGroup>
				)}
			</SectionLoad>

			{app.has('network') && (
				<SGroup title={t('Netzwerk')}>
					<NetworkRow onOpen={() => setNetOpen(true)} />
					{app.has('webif') && <Row id="sys-phone" icon={QrCode} label={t('Handy als Fernbedienung')} hint={t('QR-Code mit dem Handy scannen')} chevron onOk={() => setPhoneOpen(true)} />}
				</SGroup>
			)}

			{app.has('update') && (
				<SGroup title="Software">
					<Row
						id="sys-update"
						icon={CloudDownload}
						label={update?.available ? t('Update {version} verfügbar', { version: update.version ?? '' }) : t('Nach Updates suchen')}
						hint={info.data ? t('installiert: {version}', { version: info.data.version }) : undefined}
						value={update?.available ? <Badge kind="accent">{t('neu')}</Badge> : undefined}
						onOk={() => (update?.available ? setAsk('update') : info.reload())}
					/>
				</SGroup>
			)}

			<SGroup title={t('Ein/Aus')}>
				<Row id="sys-standby" icon={Moon} label="Standby" onOk={() => setAsk('standby')} />
				<Row id="sys-restart-ui" icon={RotateCcw} label={t('Oberfläche neu starten')} onOk={() => setAsk('restart-ui')} />
				<Row id="sys-reboot" icon={RefreshCw} label={t('Receiver neu starten')} onOk={() => setAsk('reboot')} />
				{info.data?.canSwitch && <Row id="sys-neutrino" icon={ArrowLeftRight} label={t('Zu Neutrino wechseln')} hint={t('evo startet wieder, wenn /var/etc/.evo angelegt wird')} onOk={() => setAsk('neutrino')} />}
				<Row id="sys-shutdown" icon={PowerOff} label={t('Ausschalten')} onOk={() => setAsk('shutdown')} />
			</SGroup>

			{netOpen && <NetworkSettings onClose={() => setNetOpen(false)} />}
			{phoneOpen && <PhoneRemote onClose={() => setPhoneOpen(false)} />}
			{ask && <Confirm title={t(POWER[ask].title)} text={t(POWER[ask].text)} confirm={t(POWER[ask].confirm)} danger={ask === 'reboot' || ask === 'shutdown'} onCancel={() => setAsk(null)} onConfirm={() => power(ask)} />}
		</Group>
	);
}

function NetworkRow({ onOpen }: { onOpen: () => void }) {
	const app = useApp();
	const net = useAsync(() => app.api.network(), [app.api]);
	const n = net.data;
	return (
		<Row
			id="sys-net"
			icon={n?.interface.startsWith('wlan') ? Wifi : Network}
			label={t('Netzwerk')}
			hint={n ? `${n.interface} · ${n.dhcp ? 'DHCP' : t('fest')} · ${n.address}` : t('wird gelesen…')}
			value={n && <Badge kind={n.connected ? 'ok' : 'error'}>{n.connected ? t('verbunden') : t('getrennt')}</Badge>}
			chevron
			onOk={onOpen}
		/>
	);
}

/** the QR code of the web interface's remote with the phone key: a phone
 *  that opens it presses the remote's keys without the login */
function PhoneRemote({ onClose }: { onClose: () => void }) {
	const app = useApp();
	const net = useAsync(() => app.api.network(), [app.api]);
	const [key, setKey] = useState<string | null>(null);
	const [renewing, setRenewing] = useState(false);
	useEffect(() => {
		app.api
			.phoneRemote()
			.then((r) => setKey(r.key))
			.catch((e: any) => app.toast(e.message, 'error'));
	}, [app.api]);
	const renew = async () => {
		setRenewing(true);
		try {
			setKey((await app.api.phoneRemote(true)).key);
			app.toast(t('Neuer Code: Handys mit dem alten müssen ihn neu scannen'), 'ok');
		} catch (e: any) {
			app.toast(e.message, 'error');
		}
		setRenewing(false);
	};
	const addr = net.data?.address;
	const url = addr && key ? `http://${addr}/webif/?remote=${key}` : null;
	const m = url ? qrMatrix(url) : null;
	return (
		<Dialog
			title={t('Handy als Fernbedienung')}
			help="settings/system/phone"
			onClose={onClose}
			footer={
				<>
					<Button id="phone-renew" variant="ghost" disabled={renewing || !key} onOk={renew}>
						{t('Neuer Code')}
					</Button>
					<Button id="phone-close" variant="primary" onOk={onClose} autoFocus>
						{t('Schließen')}
					</Button>
				</>
			}
		>
			<div className="phone-qr">
				{m ? (
					<svg className="phone-qr__code" viewBox={`-4 -4 ${m.length + 8} ${m.length + 8}`} shapeRendering="crispEdges" aria-label={url ?? ''}>
						<rect x={-4} y={-4} width={m.length + 8} height={m.length + 8} fill="#fff" />
						<path d={m.flatMap((row, y) => row.map((d, x) => (d ? `M${x} ${y}h1v1h-1z` : ''))).join('')} fill="#000" />
					</svg>
				) : (
					<Spinner />
				)}
				<p className="sgroup__note">{t('Mit der Kamera des Handys scannen: die Fernbedienung der Weboberfläche öffnet sich, ohne Anmeldung. Das Handy muss im selben Netz sein. Der Code erlaubt nur die Tasten der Fernbedienung.')}</p>
				{url && <p className="phone-qr__url">{`http://${addr}/webif/`}</p>}
			</div>
		</Dialog>
	);
}

const IP = /^(25[0-5]|2[0-4]\d|1?\d?\d)(\.(25[0-5]|2[0-4]\d|1?\d?\d)){3}$/;

/** network: DHCP or fixed address; applied by evod when saved */
export function NetworkSettings({ onClose }: { onClose: () => void }) {
	const app = useApp();
	const net = useAsync(() => app.api.network(), [app.api]);
	const [n, setN] = useState<NetworkConfig | null>(null);
	const [busy, setBusy] = useState(false);
	const cur = n ?? net.data;
	const set = (p: Partial<NetworkConfig>) => setN({ ...(cur as NetworkConfig), ...p });

	const save = async () => {
		if (!cur) return;
		if (!cur.dhcp) {
			const bad = [cur.address, cur.netmask, cur.gateway, ...cur.dns].find((v) => !IP.test(v));
			if (bad !== undefined) return app.toast(t('„{value}“ ist keine IPv4-Adresse', { value: bad || t('leer') }), 'error');
		}
		if (!/^[a-zA-Z0-9][a-zA-Z0-9-]{0,62}$/.test(cur.hostname)) return app.toast(t('Der Name darf nur Buchstaben, Ziffern und - enthalten'), 'error');
		setBusy(true);
		try {
			await app.api.setNetwork(cur);
			app.toast(t('Netzwerk gespeichert'), 'ok');
			onClose();
		} catch (e: any) {
			app.toast(e.message, 'error');
			setBusy(false);
		}
	};

	return (
		<Dialog
			title={t('Netzwerk')}
			help="settings/system/network"
			wide
			onClose={onClose}
			footer={
				<>
					<Button id="net-cancel" variant="ghost" onOk={onClose}>
						{t('Abbrechen')}
					</Button>
					<Button id="net-save" variant="primary" disabled={busy || !cur} onOk={save}>
						{t('Speichern')}
					</Button>
				</>
			}
		>
			{!cur ? (
				<Spinner />
			) : (
				<Group id="net-fields" className="sdialog" scroll>
					<p className="sgroup__note">
						{cur.interface}
						{cur.mac && <span className="num"> · {cur.mac}</span>}
					</p>
					<Toggle id="net-dhcp" icon={Timer} label={t('Automatisch (DHCP)')} hint={t('Adresse vom Router beziehen')} value={cur.dhcp} onChange={(dhcp) => set({ dhcp })} autoFocus />
					<TextField id="net-ip" label={t('IP-Adresse')} kind="ip" value={cur.address} disabled={cur.dhcp} onChange={(address) => set({ address })} />
					<TextField id="net-mask" label={t('Netzmaske')} kind="ip" value={cur.netmask} disabled={cur.dhcp} onChange={(netmask) => set({ netmask })} />
					<TextField id="net-gw" label="Gateway" kind="ip" value={cur.gateway} disabled={cur.dhcp} onChange={(gateway) => set({ gateway })} />
					<TextField id="net-dns" label={t('DNS-Server')} hint={t('mehrere mit Leerzeichen trennen')} kind="text" value={cur.dns.join(' ')} disabled={cur.dhcp} onChange={(v) => set({ dns: v.split(/[\s,]+/).filter(Boolean) })} />
					<TextField id="net-host" icon={Power} label={t('Gerätename')} hint={t('so heißt der Receiver im Netzwerk')} value={cur.hostname} onChange={(hostname) => set({ hostname })} />
				</Group>
			)}
		</Dialog>
	);
}
