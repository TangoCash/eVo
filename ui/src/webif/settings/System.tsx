/* System (screens/settings/System.tsx): operation, network, updates,
 * power. */
import { useState } from 'react';
import type { NetworkConfig, SystemInfo, SystemSettings } from '../../api/types';
import { setLang, t } from '../../lib/i18n';
import { bootMode, hasModes, imageName, modeOptions, slotHint, slotName } from '../../lib/multiboot';
import { OTHER_DIR, storageHint, storageOptions } from '../../lib/storage';
import { Card, Field, Loading, SelectField, TextField, ToggleField, useLoad, useSettingsObj, type SP } from './common';

type PowerAction = 'reboot' | 'restart-ui' | 'standby' | 'shutdown' | 'neutrino' | 'update';

const POWER: Record<PowerAction, { ask: string; done: string }> = {
	standby: { ask: 'In Standby schalten? Laufende Aufnahmen gehen weiter.', done: 'Standby' },
	'restart-ui': { ask: 'Oberfläche neu starten? evod und die Oberfläche starten neu, Aufnahmen laufen weiter.', done: 'Oberfläche startet neu' },
	reboot: { ask: 'Receiver neu starten? Laufende Aufnahmen werden beendet.', done: 'Receiver startet neu' },
	neutrino: { ask: 'Zu Neutrino wechseln? evo wird beendet, der Receiver startet ab jetzt Neutrino.', done: 'Neutrino startet' },
	shutdown: { ask: 'Receiver ausschalten? Laufende Aufnahmen werden beendet, Timer starten ihn nicht mehr.', done: 'Receiver wird ausgeschaltet' },
	update: { ask: 'Update installieren? Der Receiver startet danach neu.', done: 'Update wird installiert' },
};

const IP = /^(25[0-5]|2[0-4]\d|1?\d?\d)(\.(25[0-5]|2[0-4]\d|1?\d?\d)){3}$/;

export function SystemSection(p: SP) {
	const { api, notify, fail, has } = p;
	const sys = useSettingsObj<SystemSettings>(() => api.systemSettings(), (x) => api.setSystemSettings(x), fail, [api]);
	const info = useLoad<SystemInfo>(() => api.systemInfo(), [api]);
	const s = sys.data;
	const update = info.data?.update;
	const power = (a: PowerAction) => confirm(t(POWER[a].ask)) && api.system(a).then(() => notify(t(POWER[a].done)), fail);
	return (
		<>
			<Card title={t('Bedienung')}>
				{!s ? (
					<Loading data={s} />
				) : (
					<>
						<SelectField
							label={t('Sprache')}
							value={s.language}
							options={[
								{ value: 'de', label: 'Deutsch' },
								{ value: 'en', label: 'English' },
							]}
							onChange={(language) => sys.patch({ language }).then(() => setLang(language))}
						/>
						<SelectField label={t('Infoleiste anzeigen')} value={s.infobarSeconds} options={[3, 5, 8, 10, 0].map((v) => ({ value: v, label: v ? t('{n} Sekunden', { n: v }) : t('bis zur nächsten Taste') }))} onChange={(infobarSeconds) => sys.patch({ infobarSeconds })} />
						<SelectField label={t('Senderwahl mit Zifferntasten')} hint={t('so lange wird auf die nächste Ziffer gewartet')} value={s.zapDigitsSeconds} options={[1, 2, 3, 4].map((v) => ({ value: v, label: v === 1 ? t('{n} Sekunde', { n: v }) : t('{n} Sekunden', { n: v }) }))} onChange={(zapDigitsSeconds) => sys.patch({ zapDigitsSeconds })} />
					</>
				)}
			</Card>
			{has('storage') && <StorageCard {...p} />}
			{has('network') && <NetworkCard {...p} />}
			{has('update') && (
				<Card title="Software">
					<Field label={update?.available ? t('Update {version} verfügbar', { version: update.version ?? '' }) : t('Nach Updates suchen')} hint={info.data ? t('installiert: {version}', { version: info.data.version }) : undefined}>
						{update?.available ? (
							<button className="primary" onClick={() => power('update')}>
								{t('Installieren')}
							</button>
						) : (
							<button onClick={() => info.reload().then(() => notify(t('Gesucht')))}>{t('Suchen')}</button>
						)}
					</Field>
				</Card>
			)}
			<Card title={t('Ein/Aus')}>
				<div className="wi-row wrap">
					<button onClick={() => power('standby')}>Standby</button>
					<button onClick={() => power('restart-ui')}>{t('Oberfläche neu starten')}</button>
					<button onClick={() => power('reboot')}>{t('Receiver neu starten')}</button>
					{info.data?.canSwitch && <button onClick={() => power('neutrino')}>{t('Zu Neutrino wechseln')}</button>}
					<button className="danger" onClick={() => power('shutdown')}>
						{t('Ausschalten')}
					</button>
				</div>
			</Card>
			{has('multiboot') && <MultibootCard {...p} />}
		</>
	);
}

/** the images in the boot slots (screens/settings/Multiboot.tsx) */
function MultibootCard({ api, notify, fail }: SP) {
	const st = useLoad(() => api.multiboot(), [api]);
	const [chosen, setChosen] = useState<string | null>(null);
	const b = st.data;
	if (!b) return <Card title="Multiboot">{<Loading data={b} />}</Card>;
	const start = (s: (typeof b.slots)[number]) => {
		const mode = s.modes.length ? bootMode(b, chosen) : undefined;
		if (!confirm(`${t('{image} starten?', { image: imageName(s) })} ${t('Der Receiver startet neu mit Slot {n}.', { n: s.number })}${mode ? ` Boxmode ${mode}.` : ''} ${t('Laufende Aufnahmen werden beendet.')}`)) return;
		api.selectSlot(s.number, mode)
			.then((x) => {
				st.set(x);
				return api.system('reboot');
			})
			.then(() => notify(t('{image} startet', { image: imageName(s) })))
			.catch(fail);
	};
	return (
		<Card title="Multiboot">
			<ul className="wi-set-list">
				{b.slots.map((s) => (
					<li key={s.number}>
						<span className="grow">
							{slotName(s)}
							<br />
							<small className="dim">{slotHint(s)}</small>
						</span>
						{s.number === b.current ? <span className="wi-badge ok">{t('läuft')}</span> : s.number === b.next && <span className="wi-badge">{t('nächster Start')}</span>}
						<button className="small" disabled={s.empty} onClick={() => start(s)}>
							{t('Starten …')}
						</button>
					</li>
				))}
			</ul>
			{hasModes(b) && <SelectField label="Boxmode" hint={t('gilt für den nächsten Start; jetzt läuft {mode}', { mode: b.mode ?? '–' })} value={bootMode(b, chosen)} options={modeOptions()} onChange={setChosen} />}
		</Card>
	);
}

/** DHCP or a fixed address; evod applies it when saved */
function NetworkCard({ api, notify, fail }: SP) {
	const net = useLoad<NetworkConfig>(() => api.network(), [api]);
	const [n, setN] = useState<NetworkConfig | null>(null);
	const [busy, setBusy] = useState(false);
	const cur = n ?? net.data;
	if (!cur) return <Card title={t('Netzwerk')}>{<Loading data={cur} />}</Card>;
	const set = (x: Partial<NetworkConfig>) => setN({ ...cur, ...x });
	const save = () => {
		if (!cur.dhcp) {
			const bad = [cur.address, cur.netmask, cur.gateway, ...cur.dns].find((v) => !IP.test(v));
			if (bad !== undefined) return notify(t('„{value}“ ist keine IPv4-Adresse', { value: bad || t('leer') }), true);
		}
		if (!/^[a-zA-Z0-9][a-zA-Z0-9-]{0,62}$/.test(cur.hostname)) return notify(t('Der Name darf nur Buchstaben, Ziffern und - enthalten'), true);
		if (!cur.dhcp || cur.dhcp !== net.data?.dhcp) if (!confirm(t('Netzwerk ändern? Die Box ist danach eventuell unter einer anderen Adresse erreichbar.'))) return;
		setBusy(true);
		api.setNetwork(cur)
			.then((v) => {
				net.set(v);
				setN(null);
				notify(t('Netzwerk gespeichert'));
			}, fail)
			.finally(() => setBusy(false));
	};
	const input = (label: string, key: 'address' | 'netmask' | 'gateway' | 'hostname', hint?: string, disabled?: boolean) => (
		<Field label={label} hint={hint}>
			<input className="wi-input" style={{ width: '14em' }} value={cur[key]} disabled={disabled} onChange={(e) => set({ [key]: e.target.value })} />
		</Field>
	);
	return (
		<Card title={t('Netzwerk')} note={`${cur.interface}${cur.mac ? ' · ' + cur.mac : ''}`}>
			<Field label={t('Zustand')}>
				<span className={'wi-badge ' + (cur.connected ? 'ok' : 'err')}>{cur.connected ? t('verbunden') : t('getrennt')}</span>
			</Field>
			<ToggleField label={t('Automatisch (DHCP)')} hint={t('Adresse vom Router beziehen')} value={cur.dhcp} onChange={(dhcp) => set({ dhcp })} />
			{input(t('IP-Adresse'), 'address', undefined, cur.dhcp)}
			{input(t('Netzmaske'), 'netmask', undefined, cur.dhcp)}
			{input('Gateway', 'gateway', undefined, cur.dhcp)}
			<Field label={t('DNS-Server')} hint={t('mehrere mit Leerzeichen trennen')}>
				<input className="wi-input" style={{ width: '14em' }} value={cur.dns.join(' ')} disabled={cur.dhcp} onChange={(e) => set({ dns: e.target.value.split(/[\s,]+/).filter(Boolean) })} />
			</Field>
			{input(t('Gerätename'), 'hostname', t('so heißt der Receiver im Netzwerk'))}
			{n && (
				<div className="wi-row wi-set-modal__foot">
					<button onClick={() => setN(null)}>{t('Abbrechen')}</button>
					<button className="primary" disabled={busy} onClick={save}>
						{t('Speichern')}
					</button>
				</div>
			)}
		</Card>
	);
}

/* one directory for guide, logos and film information (screens/settings/Storage.tsx) */
function StorageCard({ api, notify, fail }: SP) {
	const st = useLoad(() => api.storage(), [api]);
	const [path, setPath] = useState(false);
	const [moving, setMoving] = useState(false);
	const s = st.data;
	const move = (dir: string) => {
		setPath(false);
		if (moving || dir === s?.dir) return;
		setMoving(true);
		api.setStorage(dir)
			.then((n) => {
				st.set(n);
				notify(t('Daten verlegt'));
			}, fail)
			.then(() => setMoving(false));
	};
	return (
		<Card title={t('Speicherort')} note={t('TV-Programm, Senderlogos sowie Film- und Serieninfos liegen zusammen in diesem Verzeichnis; vorhandene Daten ziehen mit um.')}>
			{!s ? (
				<Loading data={s} />
			) : (
				<>
					<SelectField label={t('Daten ablegen auf')} hint={moving ? t('Daten werden verlegt …') : storageHint(s)} value={path ? OTHER_DIR : s.dir} disabled={moving} options={storageOptions(s)} onChange={(v) => (v === OTHER_DIR ? setPath(true) : move(v))} />
					{path && <TextField label={t('Verzeichnis auf einem Datenträger')} value={s.dir || s.options[0]?.path || '/media/'} onChange={(v) => move(v.trim())} />}
				</>
			)}
		</Card>
	);
}
