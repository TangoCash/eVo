/* Empfang in the web interface: the TV section (screens/settings/Reception.tsx)
 * as forms — tuners and their configuration (TunerSettings.tsx), the channel
 * scan, the IPTV playlists (screens/IPTVManager.tsx) and the import from
 * neutrino (NeutrinoImport.tsx). The tuner rules are those of TunerSettings.tsx,
 * copied: that file pulls in the TV interface's dialogs and styles. */
import { useEffect, useRef, useState } from 'react';
import { ApiError } from '../../api/backend';
import type { ChannelSettings, ListUpdateStatus, LnbConfig, NeutrinoImportPart, Playlist, PlaylistInput, Satellite, ScanRequest, ScanStatus, SwitchType, Tuner, TunerConfig } from '../../api/types';
import { removeHint, upkeepHint } from '../../lib/channelUpkeep';
import { dayLabel, hhmm } from '../../lib/format';
import { t } from '../../lib/i18n';
import { listDate, listPositionHint, listUpdateHint, listUpdateResult } from '../../lib/listUpdate';
import { Card, Field, Loading, Modal, SelectField, TextField, ToggleField, useLoad, type Opt, type SP } from './common';

const STATE: Record<Tuner['state'], string> = { idle: 'frei', live: 'Live-TV', recording: 'nimmt auf', pip: 'zeigt Bild im Bild', epg: 'liest EPG', scan: 'Suchlauf', shared: 'an andere Box verliehen', off: 'aus' };

export function ReceptionSection(p: SP) {
	const { api, has } = p;
	const tuners = useLoad(() => (has('tuners') ? api.tuners() : Promise.resolve([] as Tuner[])), [api]);
	const sats = useLoad(() => (has('tuners') ? api.satellites() : Promise.resolve([] as Satellite[])), [api]);
	const [edit, setEdit] = useState<Tuner | null>(null);
	const [scan, setScan] = useState(false);
	const [importing, setImporting] = useState(false);
	const info = useLoad(() => (has('channel-lists') ? api.neutrinoImportInfo() : Promise.resolve(null)), [api]);
	const ii = info.data;
	const list = tuners.data ?? [];
	const [listing, setListing] = useState(false);
	const upkeep = useLoad(() => (has('channel-lists') && has('epg') ? api.channelSettings() : Promise.resolve(null)), [api]);
	const up = upkeep.data;
	const saveUpkeep = (s: Partial<Pick<ChannelSettings, 'autoUpdate' | 'autoRemove'>>) => api.setChannelSettings(s).then(upkeep.set, p.fail);
	const lists = useLoad(() => (has('list-update') ? api.listUpdate() : Promise.resolve(null)), [api]);
	useEffect(() => api.subscribe((e) => e.type === 'listupdate' && lists.reload()), [api]); // eslint-disable-line react-hooks/exhaustive-deps

	return (
		<>
			{has('tuners') && (
				<Card
					title="Tuner"
					note={
						list.some((x) => x.fbc)
							? t('FBC-Links empfangen über die Eingänge ihres Sets: automatisch verbundene teilen sich Satellit, Polarisation und Band mit einem Eingang, Einkabel-Teilnehmer schalten frei.')
							: t('Bei durchgeschleiften Tunern teilen sich beide Polarisation und Band — Aufnahmen auf anderen Transpondern sind dann nicht gleichzeitig möglich.')
					}
				>
					{!tuners.data ? (
						<Loading data={tuners.data} />
					) : (
						<ul className="wi-set-list">
							{list.map((tn) => (
								<li key={tn.index}>
									<span className="grow">
										<b>{tn.name}</b>
										<br />
										<small className="dim">{describe(tn, list, sats.data ?? undefined)}</small>
									</span>
									<span className={'wi-badge' + (tn.state === 'live' ? ' ok' : tn.state === 'recording' ? ' err' : '')}>{t(STATE[tn.state])}</span>
									{tn.signal && <span className="dim num">{tn.signal.locked ? `${tn.signal.snr}% SNR` : t('kein Signal')}</span>}
									<button className="small" onClick={() => setEdit(tn)}>
										{t('Einrichten')}
									</button>
								</li>
							))}
						</ul>
					)}
				</Card>
			)}

			{(has('scan') || has('channel-lists')) && (
				<Card title={t('Sender')}>
					{has('scan') && (
						<Field label={t('Sendersuchlauf')} hint={t('Satellit, Kabel oder Antenne nach Sendern durchsuchen')}>
							<button onClick={() => setScan(true)} disabled={!tuners.data}>
								{t('Suchlauf …')}
							</button>
						</Field>
					)}
					{has('list-update') && (
						<Field label={t('Senderlisten aus dem Internet')} hint={listUpdateHint(lists.data)}>
							<button onClick={() => setListing(true)} disabled={!lists.data}>
								{t('Auswählen …')}
							</button>
						</Field>
					)}
					{up && <ToggleField label={t('Sender automatisch aktualisieren')} hint={upkeepHint(up)} value={up.autoUpdate} onChange={(autoUpdate) => saveUpkeep({ autoUpdate })} />}
					{up && <ToggleField label={t('Verschwundene Sender entfernen')} hint={removeHint(up)} value={up.autoUpdate && up.autoRemove} disabled={!up.autoUpdate} onChange={(autoRemove) => saveUpkeep({ autoRemove })} />}
					{has('channel-lists') && (
						<Field
							label={t('Von Neutrino übernehmen')}
							hint={
								!ii
									? t('Senderlisten, Favoriten und Einstellungen')
									: !ii.available
										? t('Keine Senderliste in {from}', { from: ii.from })
										: `${t('Senderlisten, Favoriten und Einstellungen · evo hat {n} Sender', { n: ii.channels })}${ii.imported ? `, ${t('übernommen {when}', { when: `${dayLabel(ii.imported)} ${hhmm(ii.imported)}` })}` : ''}${ii.modified && ii.modified > ii.imported ? ` · ${t('Neutrinos Liste ist neuer')}` : ''}`
							}
						>
							<button onClick={() => setImporting(true)} disabled={!!ii && !ii.available}>
								{t('Übernehmen …')}
							</button>
						</Field>
					)}
				</Card>
			)}

			{has('iptv') && <PlaylistsCard {...p} />}

			{edit && tuners.data && sats.data && (
				<TunerModal
					p={p}
					tuner={edit}
					tuners={tuners.data}
					sats={sats.data}
					onClose={() => setEdit(null)}
					onSaved={(tn) => {
						setEdit(null);
						tuners.set(list.map((x) => (x.index === tn.index ? tn : x)));
					}}
				/>
			)}
			{scan && tuners.data && <ScanModal p={p} tuners={tuners.data} sats={sats.data ?? []} onClose={() => setScan(false)} />}
			{listing && lists.data && <ListUpdateModal p={p} s={lists.data} set={lists.set} sats={sats.data ?? []} onClose={() => setListing(false)} />}
			{importing && (
				<ImportModal
					p={p}
					onClose={() => setImporting(false)}
					onDone={() => {
						info.reload();
						tuners.reload();
					}}
				/>
			)}
		</>
	);
}

/* ------------------------------------------------------------ tuners */

const MODE_LABEL: Record<TunerConfig['mode'], string> = {
	off: 'Aus',
	sat: 'Satellit',
	loop: 'Durchgeschleift',
	cable: 'Kabel (DVB-C)',
	terrestrial: 'Antenne (DVB-T2)',
};

const SWITCH_LABEL: Record<SwitchType, string> = {
	none: 'Ein LNB direkt',
	toneburst: 'Toneburst (Mini-DiSEqC A/B)',
	'diseqc-1.0': 'DiSEqC 1.0 (bis 4)',
	'diseqc-1.1': 'DiSEqC 1.1 (bis 64)',
	'diseqc-1.2': 'DiSEqC 1.2 (Motor, gespeicherte Positionen)',
	usals: 'USALS (Motor, berechnet)',
	unicable: 'Unicable (EN 50494)',
	jess: 'Unicable II / JESS (EN 50607)',
};

const FBC_LINK_LABEL: Record<NonNullable<TunerConfig['fbcLink']>, string> = {
	auto: 'Automatisch',
	loop: 'Fest an einem Eingang',
	twin: 'Eigener Teilnehmer (Einkabel)',
};

const satName = (sats: Satellite[] | undefined, pos: number) => sats?.find((s) => s.position === pos)?.name ?? `${Math.abs(pos / 10).toFixed(1)}°${pos >= 0 ? 'E' : 'W'}`;
const isSat = (tn: Tuner) => tn.types.includes('DVB-S2');
const isFbcLink = (tn: Tuner) => !!tn.fbc && !tn.fbc.root;
const isPositioner = (s?: SwitchType) => s === 'diseqc-1.2' || s === 'usals';
const isSingleCable = (s?: SwitchType) => s === 'unicable' || s === 'jess';

/** CFBCTunerManager::CanLinkTo, as TunerSettings.tsx */
function canLinkTo(tn: Tuner, master: Tuner): boolean {
	if (tn.index === master.index || !isSat(master)) return false;
	if (isFbcLink(master)) return false;
	if (isFbcLink(tn)) return !!master.fbc?.root && master.fbc.setId === tn.fbc!.setId;
	return master.config.mode === 'sat';
}

function modesFor(tn: Tuner): TunerConfig['mode'][] {
	const m: TunerConfig['mode'][] = ['off'];
	if (isSat(tn)) m.push(...(isFbcLink(tn) ? (['loop'] as const) : (['sat', 'loop'] as const)));
	if (tn.types.includes('DVB-C')) m.push('cable');
	if (tn.types.includes('DVB-T2')) m.push('terrestrial');
	return m;
}

function inputsOf(c: TunerConfig): number {
	switch (c.switch) {
		case 'toneburst':
			return 2;
		case 'diseqc-1.0':
			return 4;
		case 'diseqc-1.1':
			return c.inputs ?? 16;
		case 'unicable':
		case 'jess':
			return c.unicable?.positions ?? 1;
		case 'diseqc-1.2':
		case 'usals':
			return 32;
		default:
			return 1;
	}
}

function inputLabel(s: SwitchType | undefined, i: number): string {
	const letter = String.fromCharCode(65 + i);
	switch (s) {
		case 'toneburst':
			return `Toneburst ${letter}`;
		case 'diseqc-1.0':
			return `Port ${letter}`;
		case 'diseqc-1.1':
			return t('Eingang {n}', { n: i + 1 });
		case 'unicable':
			return `Position ${letter}`;
		case 'jess':
			return `Position ${i + 1}`;
		case 'diseqc-1.2':
		case 'usals':
			return t('Satellit {n}', { n: i + 1 });
		default:
			return t('Satellit');
	}
}

function describe(tn: Tuner, all: Tuner[], sats?: Satellite[]): string {
	const c = tn.config;
	const parts: string[] = [];
	if (tn.adapter > 0) parts.push(`Adapter ${tn.adapter}`);
	if (tn.fbc) parts.push(tn.fbc.root ? t('FBC Eingang {n}', { n: tn.fbc.number }) : `FBC Link ${tn.fbc.number}`);
	const from = all.find((x) => x.index === c.loopFrom)?.name ?? '?';
	if (c.mode === 'loop' && tn.fbc && !tn.fbc.root) parts.push(c.fbcLink === 'auto' || !c.fbcLink ? t('automatisch') : c.fbcLink === 'twin' ? t('Einkabel an {from}', { from }) : t('fest an {from}', { from }));
	else if (c.mode === 'loop') parts.push(t('durchgeschleift von {from}', { from }));
	else parts.push(t(MODE_LABEL[c.mode]));
	if ((c.mode === 'sat' || c.fbcLink === 'twin') && c.switch) parts.push(t(SWITCH_LABEL[c.switch]).replace(/ \(.*\)$/, ''));
	if (isSingleCable(c.switch) && c.unicable && (c.mode === 'sat' || c.fbcLink === 'twin')) parts.push(`UB ${c.unicable.userBand}`);
	if (c.lnbs.length && (c.mode === 'sat' || c.fbcLink === 'twin')) parts.push(c.lnbs.map((l) => satName(sats, l.satellite)).join(', '));
	return parts.join(' · ');
}

const num = (v: string, fallback = 0) => (v.trim() === '' || isNaN(Number(v)) ? fallback : Number(v));
const range = (from: number, to: number, label = (i: number) => String(i)): Opt<number>[] => Array.from({ length: to - from + 1 }, (_, k) => ({ value: from + k, label: label(from + k) }));

function cableOf(tn: Tuner, c: TunerConfig): number {
	return c.mode === 'loop' && c.fbcLink === 'twin' && c.loopFrom !== undefined ? c.loopFrom : tn.index;
}

function validate(tn: Tuner, c: TunerConfig, all: Tuner[]): string | null {
	const ownSwitch = c.mode === 'sat' || (c.mode === 'loop' && c.fbcLink === 'twin');
	if (c.mode === 'loop' && (!isFbcLink(tn) || c.fbcLink !== 'auto')) {
		const m = all.find((x) => x.index === c.loopFrom);
		if (!m || !canLinkTo(tn, m)) return t('Bitte den Tuner wählen, an dem dieser hängt.');
	}
	if (c.mode === 'loop' && c.fbcLink === 'twin' && !isSingleCable(c.switch)) return t('Ein eigener Teilnehmer braucht Unicable oder JESS.');
	if (!ownSwitch) return null;
	if (!c.lnbs.length) return t('Mindestens einen Satelliten zuordnen.');
	if (isSingleCable(c.switch)) {
		if (!c.unicable?.frequency) return t('Die Frequenz des User Bands fehlt.');
		const shared = all.filter((x) => x.index !== tn.index && isSingleCable(x.config.switch) && x.config.unicable && (x.config.mode === 'sat' || x.config.fbcLink === 'twin'));
		const clash = shared.find((x) => x.config.unicable!.userBand === c.unicable!.userBand && (cableOf(tn, c) === cableOf(x, x.config) || x.config.unicable!.frequency === c.unicable!.frequency));
		if (clash) return t('User Band {ub} nutzt schon {name}.', { ub: c.unicable.userBand, name: clash.name });
	}
	if (c.switch === 'usals' && !c.positioner) return t('Für USALS fehlt der Standort.');
	return null;
}

function TunerModal({ p, tuner, tuners, sats, onClose, onSaved }: { p: SP; tuner: Tuner; tuners: Tuner[]; sats: Satellite[]; onClose: () => void; onSaved: (tn: Tuner) => void }) {
	const [c, setC] = useState<TunerConfig>(() => ({ ...tuner.config, switch: tuner.config.switch ?? 'none', fbcLink: isFbcLink(tuner) ? tuner.config.fbcLink ?? 'auto' : undefined }));
	const [busy, setBusy] = useState(false);
	const set = (x: Partial<TunerConfig>) => setC((o) => ({ ...o, ...x }));

	const link = isFbcLink(tuner);
	const masters = tuners.filter((m) => canLinkTo(tuner, m));
	const ownSwitch = c.mode === 'sat' || (c.mode === 'loop' && c.fbcLink === 'twin');
	const needsMaster = c.mode === 'loop' && (!link || c.fbcLink !== 'auto');
	const n = inputsOf(c);
	const fixed = n <= 4;
	const sw = c.switch ?? 'none';
	const uc = c.unicable ?? { userBand: 1, frequency: 0, positions: 1 };
	const setUc = (x: Partial<NonNullable<TunerConfig['unicable']>>) => setC((o) => ({ ...o, unicable: { ...(o.unicable ?? { userBand: 1, frequency: 0, positions: 1 }), ...x } }));
	const pos = (x: Partial<NonNullable<TunerConfig['positioner']>>) => set({ positioner: { latitude: c.positioner?.latitude ?? 0, longitude: c.positioner?.longitude ?? 0, motorAt18V: !!c.positioner?.motorAt18V, ...x } });

	const lnb = (input: number) => c.lnbs.find((l) => l.input === input);
	const setLnb = (input: number, l: Partial<LnbConfig> | null) =>
		setC((o) => {
			const rest = o.lnbs.filter((x) => x.input !== input);
			if (!l) return { ...o, lnbs: rest };
			const base: LnbConfig = o.lnbs.find((x) => x.input === input) ?? { input, satellite: 192, lnb: 'universal' };
			return { ...o, lnbs: [...rest, { ...base, ...l }].sort((a, b) => a.input - b.input) };
		});
	const rows = fixed ? Array.from({ length: n }, (_, i) => i) : c.lnbs.filter((l) => l.input < n).map((l) => l.input);
	const free = Array.from({ length: n }, (_, i) => i).filter((i) => !lnb(i));

	const satOptions: Opt<number>[] = [{ value: -9999, label: t('nicht belegt') }, ...sats.map((s) => ({ value: s.position, label: s.name }))];
	const switchOptions = (Object.keys(SWITCH_LABEL) as SwitchType[]).filter((s) => !(c.mode === 'loop' && c.fbcLink === 'twin') || isSingleCable(s)).map((s) => ({ value: s, label: t(SWITCH_LABEL[s]) }));

	const changeSwitch = (s: SwitchType) =>
		setC((o) => {
			const next: TunerConfig = { ...o, switch: s };
			if (isSingleCable(s)) {
				const maxUb = s === 'jess' ? 32 : 8;
				const maxPos = s === 'jess' ? 64 : 2;
				const u = o.unicable ?? { userBand: 1, frequency: 1210, positions: 1 };
				next.unicable = { ...u, userBand: Math.min(u.userBand, maxUb), positions: Math.min(u.positions, maxPos) };
			}
			if (s === 'usals' && !o.positioner) next.positioner = { latitude: 51.0, longitude: 10.0, motorAt18V: false };
			return next;
		});

	const save = async () => {
		const cfg: TunerConfig = { ...c, lnbs: ownSwitch ? c.lnbs.filter((l) => l.input < n) : [] };
		if (!link) delete cfg.fbcLink;
		if (!needsMaster) delete cfg.loopFrom;
		const err = validate(tuner, cfg, tuners);
		if (err) return p.notify(err, true);
		setBusy(true);
		try {
			onSaved(await p.api.setTunerConfig(tuner.index, cfg));
			p.notify(t('{name} gespeichert', { name: tuner.name }));
		} catch (e) {
			p.fail(e);
			setBusy(false);
		}
	};

	return (
		<Modal
			title={tuner.name}
			wide
			onClose={onClose}
			footer={
				<>
					<button onClick={onClose}>{t('Abbrechen')}</button>
					<button className="primary" disabled={busy} onClick={save}>
						{t('Speichern')}
					</button>
				</>
			}
		>
			<p className="dim small">
				<span className="num">
					/dev/dvb/adapter{tuner.adapter}/frontend{tuner.frontend}
				</span>
				{tuner.fbc && ' · '}
				{tuner.fbc &&
					(tuner.fbc.root
						? t('FBC-Tuner, Eingang {n}: hier hängt das Kabel. Die Link-Tuner desselben Sets nutzen seine Satelliten mit.', { n: tuner.fbc.number })
						: t('FBC-Link {n}: hat keinen eigenen Eingang und empfängt über einen Eingang des Sets.', { n: tuner.fbc.number }))}
			</p>

			<SelectField label={t('Anschluss')} value={c.mode} options={modesFor(tuner).map((m) => ({ value: m, label: link && m === 'loop' ? t('FBC-Link') : t(MODE_LABEL[m]) }))} onChange={(mode) => set({ mode })} />

			{c.mode === 'loop' && link && (
				<SelectField
					label={t('Verbindung')}
					hint={
						c.fbcLink === 'auto'
							? t('wählt beim Umschalten einen Eingang, der denselben Satelliten, dieselbe Polarisation und dasselbe Band schon führt')
							: c.fbcLink === 'loop'
								? t('immer derselbe Eingang; Polarisation und Band bestimmt dessen Tuner')
								: t('auf dem Kabel eines Eingangs, aber mit eigenem User Band — schaltet frei')
					}
					value={c.fbcLink ?? 'auto'}
					options={(Object.keys(FBC_LINK_LABEL) as NonNullable<TunerConfig['fbcLink']>[]).map((v) => ({ value: v, label: t(FBC_LINK_LABEL[v]) }))}
					onChange={(fbcLink) =>
						setC((o) => ({
							...o,
							fbcLink,
							loopFrom: fbcLink === 'auto' ? undefined : o.loopFrom ?? masters[0]?.index,
							switch: fbcLink === 'twin' && !isSingleCable(o.switch) ? 'unicable' : o.switch,
							unicable: fbcLink === 'twin' ? o.unicable ?? { userBand: 2, frequency: 0, positions: 1 } : o.unicable,
						}))
					}
				/>
			)}

			{needsMaster && (
				<SelectField
					label={link ? t('Eingang') : t('Signal von')}
					hint={masters.length ? (link ? t('FBC-Eingang desselben Sets') : t('Dieser Tuner hängt am Ausgang eines anderen')) : t('Kein Tuner, an dem dieser hängen kann')}
					value={c.loopFrom ?? masters[0]?.index ?? -1}
					options={masters.length ? masters.map((m) => ({ value: m.index, label: m.name })) : [{ value: -1, label: '—' }]}
					onChange={(loopFrom) => set({ loopFrom })}
					disabled={!masters.length}
				/>
			)}

			{ownSwitch && <SelectField label={t('Schaltung')} value={sw} options={switchOptions} onChange={changeSwitch} />}

			{ownSwitch && (sw === 'diseqc-1.0' || sw === 'diseqc-1.1') && (
				<>
					<SelectField label={t('Wiederholungen')} hint={t('für Schalter, die den ersten Befehl verschlucken')} value={c.repeats ?? 0} options={range(0, 3)} onChange={(repeats) => set({ repeats })} />
					{sw === 'diseqc-1.0' && <ToggleField label={t('Toneburst dahinter')} hint={t('ein Toneburst-Schalter hinter dem DiSEqC-Schalter')} value={!!c.toneBurstAfter} onChange={(toneBurstAfter) => set({ toneBurstAfter })} />}
					{sw === 'diseqc-1.1' && (
						<>
							<SelectField label={t('Eingänge')} value={c.inputs ?? 16} options={[4, 8, 16, 32, 64].map((v) => ({ value: v, label: String(v) }))} onChange={(inputs) => set({ inputs })} />
							<SelectField
								label={t('Befehlsfolge')}
								hint={t('welcher Schalter zuerst angesprochen wird')}
								value={c.order ?? 'uncommitted-first'}
								options={[
									{ value: 'uncommitted-first', label: t('Uncommitted zuerst') },
									{ value: 'committed-first', label: t('Committed zuerst') },
								]}
								onChange={(order) => set({ order })}
							/>
						</>
					)}
				</>
			)}

			{ownSwitch && isSingleCable(sw) && (
				<>
					<SelectField label={t('Teilnehmer (User Band)')} hint={t('jeder Receiver am Kabel braucht ein eigenes')} value={uc.userBand} options={range(1, sw === 'jess' ? 32 : 8, (i) => `UB ${i}`)} onChange={(userBand) => setUc({ userBand })} />
					<TextField label={t('Frequenz des User Bands')} hint={t('MHz, steht auf dem Multischalter')} type="number" width="120px" value={uc.frequency ? String(uc.frequency) : ''} placeholder={t('z. B. 1210')} onChange={(v) => setUc({ frequency: num(v) })} />
					<SelectField label={t('Positionen')} hint={sw === 'jess' ? t('Satelliten am Multischalter') : t('A/B: zwei Satelliten')} value={uc.positions} options={range(1, sw === 'jess' ? 64 : 2)} onChange={(positions) => setUc({ positions })} />
					<TextField label="PIN" hint={t('nur bei Anlagen mit PIN-Schutz')} type="number" width="120px" value={uc.pin !== undefined ? String(uc.pin) : ''} placeholder={t('keine')} onChange={(v) => setUc({ pin: v.trim() === '' ? undefined : Math.max(0, Math.min(255, num(v))) })} />
				</>
			)}

			{ownSwitch && sw === 'usals' && (
				<>
					<TextField label={t('Breitengrad')} hint={t('Standort der Schüssel, Nord positiv')} type="number" width="120px" value={String(c.positioner?.latitude ?? '')} onChange={(v) => pos({ latitude: num(v) })} />
					<TextField label={t('Längengrad')} hint={t('Ost positiv')} type="number" width="120px" value={String(c.positioner?.longitude ?? '')} onChange={(v) => pos({ longitude: num(v) })} />
				</>
			)}
			{ownSwitch && isPositioner(sw) && <ToggleField label={t('Motor mit 18 V drehen')} hint={t('schneller, braucht ein kräftiges Netzteil')} value={!!c.positioner?.motorAt18V} onChange={(motorAt18V) => pos({ motorAt18V })} />}

			{c.mode === 'terrestrial' && <ToggleField label={t('Antennenspeisung (5 V)')} hint={t('nur für aktive Antennen ohne eigenes Netzteil')} value={!!c.antennaPower} onChange={(antennaPower) => set({ antennaPower })} />}

			{ownSwitch &&
				rows.map((input) => {
					const l = lnb(input);
					return (
						<div key={input}>
							<h3>{inputLabel(sw, input)}</h3>
							<SelectField label={t('Satellit')} value={l ? l.satellite : -9999} options={satOptions} onChange={(v) => setLnb(input, v === -9999 ? null : { satellite: v })} />
							{l && (
								<>
									<SelectField
										label="LNB"
										value={l.lnb}
										options={[
											{ value: 'universal', label: 'Universal (9750/10600)' },
											{ value: 'single', label: t('Single (ein Oszillator)') },
											{ value: 'c-band', label: 'C-Band (5150)' },
											{ value: 'custom', label: t('Eigene Werte') },
										]}
										onChange={(v) => setLnb(input, { lnb: v, lofLow: v === 'single' ? l.lofLow ?? 10750 : v === 'custom' ? l.lofLow ?? 9750 : undefined, lofHigh: v === 'custom' ? l.lofHigh ?? 10600 : undefined, lofSwitch: v === 'custom' ? l.lofSwitch ?? 11700 : undefined })}
									/>
									{(l.lnb === 'single' || l.lnb === 'custom') && <TextField label={l.lnb === 'single' ? t('Oszillator') : t('Oszillator Low')} hint="MHz" type="number" width="120px" value={String(l.lofLow ?? '')} onChange={(v) => setLnb(input, { lofLow: num(v) })} />}
									{l.lnb === 'custom' && (
										<>
											<TextField label={t('Oszillator High')} hint="MHz" type="number" width="120px" value={String(l.lofHigh ?? '')} onChange={(v) => setLnb(input, { lofHigh: num(v) })} />
											<TextField label={t('Umschaltfrequenz')} hint={t('MHz, ab hier High-Band')} type="number" width="120px" value={String(l.lofSwitch ?? '')} onChange={(v) => setLnb(input, { lofSwitch: num(v) })} />
										</>
									)}
									{sw === 'diseqc-1.2' && <SelectField label={t('Motorposition')} value={l.rotorIndex ?? input + 1} options={range(1, 255)} onChange={(rotorIndex) => setLnb(input, { rotorIndex })} />}
								</>
							)}
						</div>
					);
				})}
			{ownSwitch && !fixed && free.length > 0 && (
				<Field label={isPositioner(sw) ? t('Satellit hinzufügen') : t('Eingang belegen')} hint={isPositioner(sw) ? undefined : t('{input} ist der nächste freie', { input: inputLabel(sw, free[0]) })}>
					<button className="small" onClick={() => setLnb(free[0], { satellite: sats.find((s) => !c.lnbs.some((l) => l.satellite === s.position))?.position ?? 192, rotorIndex: sw === 'diseqc-1.2' ? free[0] + 1 : undefined })}>
						+
					</button>
				</Field>
			)}
		</Modal>
	);
}

/* ------------------------------------------------------------ scan */

function ScanModal({ p, tuners, sats, onClose }: { p: SP; tuners: Tuner[]; sats: Satellite[]; onClose: () => void }) {
	const { api } = p;
	const usable = tuners.filter((x) => x.config.mode !== 'off' && x.config.mode !== 'loop');
	const first = usable[0];
	const kindOf = (x?: Tuner): ScanRequest['kind'] => (x?.config.mode === 'cable' ? 'cable' : x?.config.mode === 'terrestrial' ? 'terrestrial' : 'sat');
	const [req, setReq] = useState<ScanRequest>({ tuner: first?.index ?? 0, kind: kindOf(first), satellites: first?.config.lnbs.map((l) => l.satellite), network: true, freeOnly: false, clear: false, region: 'full' });
	const [status, setStatus] = useState<ScanStatus | null>(null);
	// cable networks / terrestrial regions from the box's lists
	const regions = useLoad(() => (req.kind === 'sat' ? Promise.resolve([]) : api.scanRegions(req.kind)), [api, req.kind]);
	const poll = useRef<number>();
	const tuner = tuners.find((x) => x.index === req.tuner);

	useEffect(() => {
		// a scan already running (started on the TV) shows its progress
		api.scanStatus().then(
			(s) => s.running && setStatus(s),
			() => undefined,
		);
		const off = api.subscribe((e) => e.type === 'scan' && setStatus(e.status));
		return () => {
			off();
			window.clearInterval(poll.current);
		};
	}, [api]);
	useEffect(() => {
		if (status?.running && !poll.current) poll.current = window.setInterval(() => api.scanStatus().then(setStatus, () => undefined), 1500);
		if (status && !status.running) {
			window.clearInterval(poll.current);
			poll.current = undefined;
		}
	}, [api, status]);

	const start = () => api.startScan(req).then(setStatus, p.fail);
	const stop = () => api.stopScan().catch(p.fail);
	const running = !!status?.running;
	const done = status && !status.running;

	return (
		<Modal
			title={t('Sendersuchlauf')}
			wide
			onClose={() => (running ? undefined : onClose())}
			footer={
				!status ? (
					<>
						<button onClick={onClose}>{t('Abbrechen')}</button>
						<button className="primary" disabled={!usable.length} onClick={start}>
							{t('Suchlauf starten')}
						</button>
					</>
				) : running ? (
					<button className="danger" onClick={stop}>
						{t('Abbrechen')}
					</button>
				) : (
					<button className="primary" onClick={onClose}>
						{t('Fertig')}
					</button>
				)
			}
		>
			{!status ? (
				!usable.length ? (
					<p>{t('Kein Tuner ist eingerichtet. Zuerst unter „Tuner“ einen Anschluss wählen.')}</p>
				) : (
					<>
						<SelectField
							label="Tuner"
							value={req.tuner}
							options={usable.map((x) => ({ value: x.index, label: x.name }))}
							onChange={(i) => {
								const x = tuners.find((y) => y.index === i);
								setReq((r) => ({ ...r, tuner: i, kind: kindOf(x), satellites: x?.config.lnbs.map((l) => l.satellite), region: kindOf(x) === r.kind ? r.region : 'full' }));
							}}
						/>
						{req.kind === 'sat' &&
							tuner?.config.lnbs.map((l) => (
								<ToggleField
									key={l.satellite}
									label={satName(sats, l.satellite)}
									value={!!req.satellites?.includes(l.satellite)}
									onChange={(on) => setReq((r) => ({ ...r, satellites: on ? [...(r.satellites ?? []), l.satellite] : (r.satellites ?? []).filter((s) => s !== l.satellite) }))}
								/>
							))}
						{req.kind !== 'sat' && (
							<SelectField
								label={req.kind === 'cable' ? t('Kabelnetz') : t('Region')}
								value={req.region ?? 'full'}
								options={(regions.data ?? [{ id: 'full', name: '', transponders: 0 }]).map((g) => ({ value: g.id, label: g.id === 'full' ? t('Alle Kanäle') : `${g.name} (${g.transponders})` }))}
								onChange={(region) => setReq((r) => ({ ...r, region }))}
							/>
						)}
						<ToggleField label={t('Netzwerksuche')} hint={t('weitere Transponder aus der NIT übernehmen')} value={!!req.network} onChange={(network) => setReq((r) => ({ ...r, network }))} />
						<ToggleField label={t('Nur unverschlüsselte Sender')} value={!!req.freeOnly} onChange={(freeOnly) => setReq((r) => ({ ...r, freeOnly }))} />
						<ToggleField label={t('Bisherige Sender ersetzen')} hint={t('sonst werden neue ergänzt, Favoriten bleiben in jedem Fall')} value={!!req.clear} onChange={(clear) => setReq((r) => ({ ...r, clear }))} />
					</>
				)
			) : (
				<div>
					<div className="wi-row">
						<b className="num">{Math.round(status.progress * 100)}%</b>
						<span className="dim grow">{done ? (status.error ? status.error : t('Suchlauf abgeschlossen')) : status.transponder ?? t('Startet…')}</span>
					</div>
					<i className="bar">
						<i style={{ width: `${Math.round(status.progress * 100)}%` }} />
					</i>
					<p>
						<b className="num">{status.tv}</b> TV · <b className="num">{status.radio}</b> Radio
					</p>
					<p className="dim small">{status.found.slice(-12).join(' · ')}</p>
				</div>
			)}
		</Modal>
	);
}

/* ------------------------------------------------------------ import from neutrino */

type Mode = 'overwrite' | 'merge';

const PARTS: { part: NeutrinoImportPart; feature: string; label: string }[] = [
	{ part: 'channels', feature: 'channel-lists', label: 'Senderlisten und Favoriten' },
	{ part: 'tuners', feature: 'tuners', label: 'Tunereinstellungen' },
	{ part: 'recordings', feature: 'recordings', label: 'Aufnahmeverzeichnis' },
	{ part: 'weather', feature: 'weather', label: 'Wetter: Ort und API-Schlüssel' },
	{ part: 'meta', feature: 'tmdb', label: 'TMDB-Schlüssel' },
	{ part: 'logos', feature: 'channel-logos', label: 'Logo-Verzeichnis' },
];

const nr = (v: unknown) => (typeof v === 'number' ? v : 0);

function summary(part: NeutrinoImportPart, mode: Mode, r: Record<string, unknown>): string {
	switch (part) {
		case 'channels':
			return mode === 'overwrite'
				? t('{n} Sender in {lists} Listen', { n: nr(r.channels), lists: nr(r.lists) })
				: [t('{n} Sender neu', { n: nr(r.channelsAdded) }), t('{n} geändert', { n: nr(r.channelsUpdated) }), t('{n} Listen neu', { n: nr(r.listsAdded) }), t('{n} ergänzt', { n: nr(r.listsGrown) }), t('{n} Favoriten neu', { n: nr(r.favoritesAdded) })].join(' · ');
		case 'tuners':
			return nr(r.tunersChanged) ? `${t('{n} Tuner geändert', { n: nr(r.tunersChanged) })}${nr(r.lnbsAdded) ? ` (${t('{n} Satelliten neu', { n: nr(r.lnbsAdded) })})` : ''}` : t('unverändert');
		case 'recordings':
			return typeof r.dir === 'string' ? r.dir : t('unverändert');
		case 'weather':
			return [r.place ? t('Ort übernommen') : '', r.key ? t('Schlüssel übernommen') : ''].filter(Boolean).join(' · ') || t('unverändert');
		case 'meta':
			return r.key ? t('Schlüssel übernommen') : t('unverändert');
		case 'logos':
			return r.added && typeof r.dir === 'string' ? r.dir : t('unverändert');
	}
}

function ImportModal({ p, onClose, onDone }: { p: SP; onClose: () => void; onDone: () => void }) {
	const parts = PARTS.filter((x) => p.has(x.feature));
	const [mode, setMode] = useState<Mode | null>(null);
	const [results, setResults] = useState<Record<string, { ok: boolean; text: string }>>({});
	const done = !!mode && parts.every((x) => results[x.part]);

	const run = async (m: Mode) => {
		if (m === 'overwrite' && !confirm(t('Evos Listen und Einstellungen durch Neutrinos ersetzen?'))) return;
		setMode(m);
		for (const x of parts) {
			try {
				const r = await p.api.importFromNeutrino(x.part, m);
				setResults((o) => ({ ...o, [x.part]: { ok: true, text: summary(x.part, m, r) } }));
			} catch (e) {
				// writing needs the login: the page asks for it
				if (e instanceof ApiError && e.status === 401) {
					p.fail(e);
					setMode(null);
					return;
				}
				setResults((o) => ({ ...o, [x.part]: { ok: false, text: e instanceof Error ? e.message : String(e) } }));
			}
		}
		onDone();
	};

	return (
		<Modal
			title={t('Von Neutrino übernehmen')}
			onClose={() => (mode && !done ? undefined : onClose())}
			footer={
				!mode ? (
					<>
						<button onClick={onClose}>{t('Abbrechen')}</button>
						<button className="primary" onClick={() => run('merge')}>
							{t('Zusammenführen')}
						</button>
						<button className="danger" onClick={() => run('overwrite')}>
							{t('Überschreiben')}
						</button>
					</>
				) : done ? (
					<button className="primary" onClick={onClose}>
						{t('Fertig')}
					</button>
				) : undefined
			}
		>
			{!mode ? (
				<>
					<p>{t('Neutrinos Listen und Einstellungen noch einmal in evos eigene Dateien übernehmen – nach einem Suchlauf oder neuen Favoriten in Neutrino.')}</p>
					<ul>
						{parts.map((x) => (
							<li key={x.part}>{t(x.label)}</li>
						))}
					</ul>
					<p className="dim">
						<b>{t('Zusammenführen')}</b> {t('fügt neue Sender und Listen hinzu, ergänzt gleichnamige Listen und Favoriten und füllt fehlende Einstellungen.')} <b>{t('Überschreiben')}</b>{' '}
						{t('ersetzt evos Listen und Einstellungen durch Neutrinos; evos Favoriten bleiben, soweit ihre Sender noch da sind.')}
					</p>
				</>
			) : (
				<ul className="wi-set-list">
					{parts.map((x) => {
						const r = results[x.part];
						return (
							<li key={x.part}>
								{r ? <span className={'wi-badge ' + (r.ok ? 'ok' : 'err')}>{r.ok ? '✓' : '!'}</span> : <span className="wi-badge">…</span>}
								<span className="grow">{t(x.label)}</span>
								<span className="dim">{r?.text ?? '…'}</span>
							</li>
						);
					})}
				</ul>
			)}
		</Modal>
	);
}

/* ------------------------------------------------- lists from the net */

function ListUpdateModal({ p, s, set, sats, onClose }: { p: SP; s: ListUpdateStatus; set: (s: ListUpdateStatus) => void; sats: Satellite[]; onClose: () => void }) {
	const { api } = p;
	const run = (f: () => Promise<ListUpdateStatus>) => f().then(set, p.fail);
	const chosen = s.positions.filter((x) => x.selected).map((x) => x.id);
	const installing = s.busy === 'install';
	return (
		<Modal
			title={t('Senderlisten aus dem Internet')}
			onClose={onClose}
			footer={
				<>
					<button onClick={onClose}>{t('Schließen')}</button>
					<button className="primary" disabled={!chosen.length || !!s.busy} onClick={() => run(() => api.installListUpdate())}>
						{installing ? t('Lädt …') : t('Listen laden')}
					</button>
				</>
			}
		>
			<p className="dim">
				{s.busy && !s.positions.length ? t('Sieht nach, welche Listen es gibt …') : t('Fertige Listen von {source}', { source: s.source })}
				{s.date && ` · ${t('Stand {date}', { date: listDate(s.date) })}`}
			</p>
			{s.positions.map((x) => (
				<ToggleField
					key={x.id}
					label={x.position === undefined ? x.id : satName(sats, x.position)}
					hint={listPositionHint(x)}
					value={x.selected}
					disabled={installing}
					onChange={(on) => run(() => api.setListUpdate({ positions: on ? [...chosen, x.id] : chosen.filter((c) => c !== x.id) }))}
				/>
			))}
			{!!s.positions.length && (
				<ToggleField
					label={t('Bisherige Sender ersetzen')}
					hint={t('nur die der gewählten Satelliten; sonst werden neue ergänzt. Favoriten und eigene Listen bleiben')}
					value={s.mode === 'replace'}
					disabled={installing}
					onChange={(on) => run(() => api.setListUpdate({ mode: on ? 'replace' : 'merge' }))}
				/>
			)}
			{s.error ? <p>{s.error}</p> : installing ? <p>{t('Die Senderlisten werden geladen …')}</p> : s.result && <p>{listUpdateResult(s.result)}</p>}
		</Modal>
	);
}

/* ------------------------------------------------------------ IPTV */

const UPDATE: Record<Playlist['autoUpdate'], string> = { off: 'Nie', start: 'Beim Start', daily: 'Täglich' };

function PlaylistsCard(p: SP) {
	const { api } = p;
	const lists = useLoad(() => api.playlists(), [api]);
	const [editing, setEditing] = useState<Playlist | 'new' | null>(null);
	const latest = useRef(lists);
	latest.current = lists;
	useEffect(
		() =>
			api.subscribe((e) => {
				if (e.type !== 'playlist') return;
				const l = latest.current;
				if (e.playlist.status !== 'updating') l.reload();
				else l.set((l.data ?? []).map((x) => (x.id === e.playlist.id ? e.playlist : x)));
			}),
		[api],
	);
	const playlists = lists.data ?? [];

	const refresh = (pl: Playlist) =>
		api.refreshPlaylist(pl.id).then((r) => {
			lists.set(playlists.map((x) => (x.id === pl.id ? r : x)));
			p.notify(t('„{name}“ wird neu geladen', { name: pl.name }));
		}, p.fail);
	const remove = (pl: Playlist) => {
		if (!confirm(t('„{title}“ löschen?', { title: pl.name }) + '\n' + t('Die Playlist und ihre {n} Sender verschwinden aus allen Listen. Die Quelle selbst bleibt unberührt.', { n: pl.channelCount }))) return;
		api.deletePlaylist(pl.id).then(() => {
			lists.set(playlists.filter((x) => x.id !== pl.id));
			setEditing(null);
			p.notify(t('„{title}“ gelöscht', { title: pl.name }));
		}, p.fail);
	};

	return (
		<Card title={t('IPTV-Playlists')} wide note={t('M3U/M3U8 hinzufügen und verwalten')}>
			{!lists.data ? (
				<Loading data={lists.data} />
			) : (
				<ul className="wi-set-list">
					{playlists.map((pl) => (
						<li key={pl.id}>
							<span className="grow" style={{ minWidth: 0 }}>
								<b>{pl.name}</b> {pl.status === 'updating' && <span className="wi-badge accent">{t('Lädt')}</span>}
								{pl.status === 'error' && <span className="wi-badge err">{t('Fehler')}</span>}
								<br />
								<small className="dim">
									{pl.location} · {pl.channelCount === 1 ? t('1 Sender') : t('{n} Sender', { n: pl.channelCount })} · {pl.epgUrl ? 'XMLTV' : t('kein EPG')} · {pl.updated ? `${dayLabel(pl.updated)} ${hhmm(pl.updated)}` : t('nie geladen')}
								</small>
								{pl.status === 'error' && pl.error && (
									<>
										<br />
										<small className="wi-err">{pl.error}</small>
									</>
								)}
							</span>
							<button className="small" onClick={() => refresh(pl)}>
								{t('Neu laden')}
							</button>
							<button className="small" onClick={() => setEditing(pl)}>
								{t('Bearbeiten')}
							</button>
							<button className="small danger" onClick={() => remove(pl)}>
								{t('Löschen')}
							</button>
						</li>
					))}
					{!playlists.length && <li className="dim">{t('Eine M3U- oder M3U8-Adresse (http/https) oder eine Datei auf der Box hinzufügen. Sender, Gruppen, Logos und die XMLTV-Adresse werden übernommen.')}</li>}
				</ul>
			)}
			<div className="wi-row" style={{ marginTop: 10 }}>
				<button className="primary" onClick={() => setEditing('new')}>
					{t('Playlist hinzufügen')}
				</button>
			</div>
			{editing && (
				<PlaylistModal
					p={p}
					playlist={editing === 'new' ? null : editing}
					onClose={() => setEditing(null)}
					onSaved={(pl) => {
						setEditing(null);
						lists.set(playlists.some((x) => x.id === pl.id) ? playlists.map((x) => (x.id === pl.id ? pl : x)) : [...playlists, pl]);
					}}
					onDelete={remove}
				/>
			)}
		</Card>
	);
}

function nameFrom(loc: string) {
	const last = loc.replace(/[?#].*$/, '').split('/').filter(Boolean).pop() ?? 'Playlist';
	return decodeURIComponent(last).replace(/\.m3u8?$/i, '') || 'Playlist';
}

function PlaylistModal({ p, playlist, onClose, onSaved, onDelete }: { p: SP; playlist: Playlist | null; onClose: () => void; onSaved: (pl: Playlist) => void; onDelete: (pl: Playlist) => void }) {
	const [v, setV] = useState<PlaylistInput>(
		playlist ? { name: playlist.name, kind: playlist.kind, location: playlist.location, epgUrl: playlist.epgUrl, autoUpdate: playlist.autoUpdate } : { name: '', kind: 'url', location: '', epgUrl: '', autoUpdate: 'daily' },
	);
	const [busy, setBusy] = useState(false);
	const set = (x: Partial<PlaylistInput>) => setV((o) => ({ ...o, ...x }));
	const valid = v.location.trim() !== '' && (v.kind === 'file' ? v.location.startsWith('/') : /^https?:\/\/./.test(v.location));

	const save = async () => {
		if (!valid) return p.notify(v.kind === 'file' ? t('Der Pfad muss mit / beginnen') : t('Die Adresse muss mit http:// oder https:// beginnen'), true);
		setBusy(true);
		const input = { ...v, name: v.name.trim() || nameFrom(v.location), epgUrl: v.epgUrl?.trim() || undefined };
		try {
			onSaved(playlist ? await p.api.updatePlaylist(playlist.id, input) : await p.api.addPlaylist(input));
			p.notify(playlist ? t('Playlist gespeichert') : t('„{name}“ wird importiert', { name: input.name }));
		} catch (e) {
			p.fail(e);
			setBusy(false);
		}
	};

	// typed text counts at once here: the fields only send when left
	const input = (label: string, value: string, onChange: (s: string) => void, placeholder?: string, hint?: string) => (
		<Field label={label} hint={hint}>
			<input className="wi-input" style={{ width: '340px', maxWidth: '100%' }} value={value} placeholder={placeholder} onChange={(e) => onChange(e.target.value)} />
		</Field>
	);

	return (
		<Modal
			title={playlist ? t('Playlist bearbeiten') : t('Playlist hinzufügen')}
			onClose={onClose}
			footer={
				<>
					{playlist && (
						<button className="danger" onClick={() => onDelete(playlist)}>
							{t('Löschen')}
						</button>
					)}
					<button onClick={onClose}>{t('Abbrechen')}</button>
					<button className="primary" disabled={busy || !valid} onClick={save}>
						{playlist ? t('Speichern') : t('Importieren')}
					</button>
				</>
			}
		>
			<SelectField
				label={t('Quelle')}
				value={v.kind}
				options={[
					{ value: 'url', label: t('Adresse (http/https)') },
					{ value: 'file', label: t('Datei auf der Box') },
				]}
				onChange={(kind) => set({ kind })}
			/>
			{input(v.kind === 'url' ? t('M3U-Adresse') : t('Pfad'), v.location, (location) => set({ location: location.trim() }), v.kind === 'url' ? t('https://…/liste.m3u8') : t('/media/hdd/iptv/liste.m3u'))}
			{input(t('Name'), v.name, (name) => set({ name }), v.location ? nameFrom(v.location) : t('aus der Adresse'))}
			{input(t('XMLTV-Adresse'), v.epgUrl ?? '', (epgUrl) => set({ epgUrl: epgUrl.trim() }), t('automatisch'), t('leer: url-tvg aus der Playlist'))}
			<SelectField label={t('Automatisch aktualisieren')} value={v.autoUpdate} options={(Object.keys(UPDATE) as Playlist['autoUpdate'][]).map((k) => ({ value: k, label: t(UPDATE[k]) }))} onChange={(autoUpdate) => set({ autoUpdate })} />
		</Modal>
	);
}
