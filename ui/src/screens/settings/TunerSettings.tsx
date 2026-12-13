/* One tuner's configuration: connection, switching between dish and tuner
 * (none, tone burst, DiSEqC 1.0/1.1/1.2, USALS, Unicable, JESS), LNBs per
 * input, loop-through and FBC links. The model is backend/modules/dvb/sec.h;
 * which FBC tuner may hang on which follows CFBCTunerManager::CanLinkTo
 * (backend/modules/dvb/fbc.h). */
import { useState } from 'react';
import { Plus, Satellite as SatIcon } from 'lucide-react';
import type { LnbConfig, Satellite, SwitchType, Tuner, TunerConfig } from '../../api/types';
import { useApp } from '../../lib/store';
import { useAsync } from '../../lib/hooks';
import { Dialog } from '../../components/Dialog';
import { Button, Row, Select, TextField, Toggle, type Option } from '../../components/controls';
import { Group } from '../../components/Nav';
import { Spinner } from '../../components/display';
import { t } from '../../lib/i18n';

export const MODE_LABEL: Record<TunerConfig['mode'], string> = {
	off: 'Aus',
	sat: 'Satellit',
	loop: 'Durchgeschleift',
	cable: 'Kabel (DVB-C)',
	terrestrial: 'Antenne (DVB-T2)',
};

export const SWITCH_LABEL: Record<SwitchType, string> = {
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

export const satName = (sats: Satellite[] | undefined, pos: number) => sats?.find((s) => s.position === pos)?.name ?? `${Math.abs(pos / 10).toFixed(1)}°${pos >= 0 ? 'E' : 'W'}`;

const isSat = (t: Tuner) => t.types.includes('DVB-S2');
const isFbcLink = (t: Tuner) => !!t.fbc && !t.fbc.root;
const isPositioner = (s?: SwitchType) => s === 'diseqc-1.2' || s === 'usals';
const isSingleCable = (s?: SwitchType) => s === 'unicable' || s === 'jess';

/** CFBCTunerManager::CanLinkTo: a link sees only the roots of its own set,
 *  and a link has no input to share, so nothing hangs on it */
export function canLinkTo(t: Tuner, master: Tuner): boolean {
	if (t.index === master.index || !isSat(master)) return false;
	if (isFbcLink(master)) return false;
	if (isFbcLink(t)) return !!master.fbc?.root && master.fbc.setId === t.fbc!.setId;
	return master.config.mode === 'sat';
}

function modesFor(t: Tuner): TunerConfig['mode'][] {
	const m: TunerConfig['mode'][] = ['off'];
	// an FBC link has no input of its own: it always hangs on a root
	if (isSat(t)) m.push(...(isFbcLink(t) ? (['loop'] as const) : (['sat', 'loop'] as const)));
	if (t.types.includes('DVB-C')) m.push('cable');
	if (t.types.includes('DVB-T2')) m.push('terrestrial');
	return m;
}

/** inputs a switch has: fixed ones are all shown, the others are added */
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
			return 32; // satellites on the motor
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

/** one line for the tuner list */
export function describe(tn: Tuner, all: Tuner[], sats?: Satellite[]): string {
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
const range = (from: number, to: number, label = (i: number) => String(i)): Option<number>[] => Array.from({ length: to - from + 1 }, (_, k) => ({ value: from + k, label: label(from + k) }));

/** what the backend needs and the dialog cannot leave to it */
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
		// one user band per receiver on the same cable
		const shared = all.filter((x) => x.index !== tn.index && isSingleCable(x.config.switch) && x.config.unicable && (x.config.mode === 'sat' || x.config.fbcLink === 'twin'));
		const clash = shared.find((x) => x.config.unicable!.userBand === c.unicable!.userBand && (cableOf(tn, c) === cableOf(x, x.config) || x.config.unicable!.frequency === c.unicable!.frequency));
		if (clash) return t('User Band {ub} nutzt schon {name}.', { ub: c.unicable.userBand, name: clash.name });
	}
	if (c.switch === 'usals' && !c.positioner) return t('Für USALS fehlt der Standort.');
	return null;
}

/** the input a tuner really hangs on: a twin uses its root's cable */
function cableOf(t: Tuner, c: TunerConfig): number {
	return c.mode === 'loop' && c.fbcLink === 'twin' && c.loopFrom !== undefined ? c.loopFrom : t.index;
}

export function TunerSettings({ tuner, tuners, onClose, onSaved }: { tuner: Tuner; tuners: Tuner[]; onClose: () => void; onSaved: (t: Tuner) => void }) {
	const { api, toast } = useApp();
	const sats = useAsync(() => api.satellites(), [api]);
	const [c, setC] = useState<TunerConfig>(() => ({ ...tuner.config, switch: tuner.config.switch ?? 'none', fbcLink: isFbcLink(tuner) ? tuner.config.fbcLink ?? 'auto' : undefined }));
	const [busy, setBusy] = useState(false);
	const set = (p: Partial<TunerConfig>) => setC((o) => ({ ...o, ...p }));

	const link = isFbcLink(tuner);
	const masters = tuners.filter((m) => canLinkTo(tuner, m));
	const ownSwitch = c.mode === 'sat' || (c.mode === 'loop' && c.fbcLink === 'twin');
	const needsMaster = c.mode === 'loop' && (!link || c.fbcLink !== 'auto');
	const n = inputsOf(c);
	const fixed = n <= 4;
	const sw = c.switch ?? 'none';
	const uc = c.unicable ?? { userBand: 1, frequency: 0, positions: 1 };
	const setUc = (p: Partial<NonNullable<TunerConfig['unicable']>>) => setC((o) => ({ ...o, unicable: { ...(o.unicable ?? { userBand: 1, frequency: 0, positions: 1 }), ...p } }));

	/* LNB rows are keyed by input */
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

	const satOptions: Option<number>[] = [{ value: -9999, label: t('nicht belegt') }, ...(sats.data ?? []).map((s) => ({ value: s.position, label: s.name }))];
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
		if (err) return toast(err, 'error');
		setBusy(true);
		try {
			onSaved(await api.setTunerConfig(tuner.index, cfg));
			toast(t('{name} gespeichert', { name: tuner.name }), 'ok');
		} catch (e: any) {
			toast(e.message, 'error');
			setBusy(false);
		}
	};

	return (
		<Dialog
			title={tuner.name}
			help="settings/reception/tuner"
			wide
			onClose={onClose}
			footer={
				<>
					<Button id="tn-cancel" variant="ghost" onOk={onClose}>
						{t('Abbrechen')}
					</Button>
					<Button id="tn-save" variant="primary" disabled={busy} onOk={save}>
						{t('Speichern')}
					</Button>
				</>
			}
		>
			{!sats.data ? (
				<Spinner />
			) : (
				<Group id="tuner-fields" className="sdialog" scroll>
					<p className="sgroup__note">
						<span className="num">/dev/dvb/adapter{tuner.adapter}/frontend{tuner.frontend}</span>
						{tuner.fbc && ' · '}
						{tuner.fbc &&
							(tuner.fbc.root
								? t('FBC-Tuner, Eingang {n}: hier hängt das Kabel. Die Link-Tuner desselben Sets nutzen seine Satelliten mit.', { n: tuner.fbc.number })
								: t('FBC-Link {n}: hat keinen eigenen Eingang und empfängt über einen Eingang des Sets.', { n: tuner.fbc.number }))}
					</p>

					<Select id="tn-mode" label={t('Anschluss')} value={c.mode} options={modesFor(tuner).map((m) => ({ value: m, label: link && m === 'loop' ? t('FBC-Link') : t(MODE_LABEL[m]) }))} onChange={(mode) => set({ mode })} autoFocus />

					{c.mode === 'loop' && link && (
						<Select
							id="tn-fbc"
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
						<Select
							id="tn-loop"
							label={link ? t('Eingang') : t('Signal von')}
							hint={masters.length ? (link ? t('FBC-Eingang desselben Sets') : t('Dieser Tuner hängt am Ausgang eines anderen')) : t('Kein Tuner, an dem dieser hängen kann')}
							value={c.loopFrom ?? masters[0]?.index ?? -1}
							options={masters.length ? masters.map((t) => ({ value: t.index, label: t.name })) : [{ value: -1, label: '—' }]}
							onChange={(loopFrom) => set({ loopFrom })}
							disabled={!masters.length}
						/>
					)}

					{ownSwitch && <Select id="tn-switch" label={t('Schaltung')} value={sw} options={switchOptions} onChange={changeSwitch} />}

					{ownSwitch && (sw === 'diseqc-1.0' || sw === 'diseqc-1.1') && (
						<>
							<Select id="tn-rep" label={t('Wiederholungen')} hint={t('für Schalter, die den ersten Befehl verschlucken')} value={c.repeats ?? 0} options={range(0, 3)} onChange={(repeats) => set({ repeats })} />
							{sw === 'diseqc-1.0' && <Toggle id="tn-tba" label={t('Toneburst dahinter')} hint={t('ein Toneburst-Schalter hinter dem DiSEqC-Schalter')} value={!!c.toneBurstAfter} onChange={(toneBurstAfter) => set({ toneBurstAfter })} />}
							{sw === 'diseqc-1.1' && (
								<>
									<Select
										id="tn-inputs"
										label={t('Eingänge')}
										value={c.inputs ?? 16}
										options={[4, 8, 16, 32, 64].map((v) => ({ value: v, label: String(v) }))}
										onChange={(inputs) => set({ inputs })}
									/>
									<Select
										id="tn-order"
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
							<Select id="tn-ub" label={t('Teilnehmer (User Band)')} hint={t('jeder Receiver am Kabel braucht ein eigenes')} value={uc.userBand} options={range(1, sw === 'jess' ? 32 : 8, (i) => `UB ${i}`)} onChange={(userBand) => setUc({ userBand })} />
							<TextField id="tn-ubf" label={t('Frequenz des User Bands')} hint={t('MHz, steht auf dem Multischalter')} kind="number" value={uc.frequency ? String(uc.frequency) : ''} placeholder={t('z. B. 1210')} onChange={(v) => setUc({ frequency: num(v) })} />
							<Select id="tn-pos" label={t('Positionen')} hint={sw === 'jess' ? t('Satelliten am Multischalter') : t('A/B: zwei Satelliten')} value={uc.positions} options={range(1, sw === 'jess' ? 64 : 2)} onChange={(positions) => setUc({ positions })} />
							<TextField id="tn-pin" label="PIN" hint={t('nur bei Anlagen mit PIN-Schutz')} kind="number" value={uc.pin !== undefined ? String(uc.pin) : ''} placeholder={t('keine')} onChange={(v) => setUc({ pin: v.trim() === '' ? undefined : Math.max(0, Math.min(255, num(v))) })} />
						</>
					)}

					{ownSwitch && sw === 'usals' && (
						<>
							<TextField id="tn-lat" label={t('Breitengrad')} hint={t('Standort der Schüssel, Nord positiv')} kind="number" value={String(c.positioner?.latitude ?? '')} onChange={(v) => set({ positioner: { latitude: num(v), longitude: c.positioner?.longitude ?? 0, motorAt18V: !!c.positioner?.motorAt18V } })} />
							<TextField id="tn-lon" label={t('Längengrad')} hint={t('Ost positiv')} kind="number" value={String(c.positioner?.longitude ?? '')} onChange={(v) => set({ positioner: { latitude: c.positioner?.latitude ?? 0, longitude: num(v), motorAt18V: !!c.positioner?.motorAt18V } })} />
						</>
					)}
					{ownSwitch && isPositioner(sw) && (
						<Toggle
							id="tn-18v"
							label={t('Motor mit 18 V drehen')}
							hint={t('schneller, braucht ein kräftiges Netzteil')}
							value={!!c.positioner?.motorAt18V}
							onChange={(motorAt18V) => set({ positioner: { latitude: c.positioner?.latitude ?? 0, longitude: c.positioner?.longitude ?? 0, motorAt18V } })}
						/>
					)}

					{c.mode === 'terrestrial' && <Toggle id="tn-5v" label={t('Antennenspeisung (5 V)')} hint={t('nur für aktive Antennen ohne eigenes Netzteil')} value={!!c.antennaPower} onChange={(antennaPower) => set({ antennaPower })} />}

					{ownSwitch &&
						rows.map((input) => {
							const l = lnb(input);
							return (
								<div key={input} className="lnb">
									<Select
										id={`tn-sat-${input}`}
										icon={SatIcon}
										label={inputLabel(sw, input)}
										value={l ? l.satellite : -9999}
										options={satOptions}
										onChange={(v) => setLnb(input, v === -9999 ? null : { satellite: v })}
									/>
									{l && (
										<>
											<Select
												id={`tn-lnb-${input}`}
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
											{(l.lnb === 'single' || l.lnb === 'custom') && <TextField id={`tn-lofl-${input}`} label={l.lnb === 'single' ? t('Oszillator') : t('Oszillator Low')} hint="MHz" kind="number" value={String(l.lofLow ?? '')} onChange={(v) => setLnb(input, { lofLow: num(v) })} />}
											{l.lnb === 'custom' && (
												<>
													<TextField id={`tn-lofh-${input}`} label={t('Oszillator High')} hint="MHz" kind="number" value={String(l.lofHigh ?? '')} onChange={(v) => setLnb(input, { lofHigh: num(v) })} />
													<TextField id={`tn-lofs-${input}`} label={t('Umschaltfrequenz')} hint={t('MHz, ab hier High-Band')} kind="number" value={String(l.lofSwitch ?? '')} onChange={(v) => setLnb(input, { lofSwitch: num(v) })} />
												</>
											)}
											{sw === 'diseqc-1.2' && <Select id={`tn-rot-${input}`} label={t('Motorposition')} value={l.rotorIndex ?? input + 1} options={range(1, 255)} onChange={(rotorIndex) => setLnb(input, { rotorIndex })} />}
										</>
									)}
								</div>
							);
						})}
					{ownSwitch && !fixed && free.length > 0 && (
						<Row
							id="tn-add"
							icon={Plus}
							label={isPositioner(sw) ? t('Satellit hinzufügen') : t('Eingang belegen')}
							hint={isPositioner(sw) ? undefined : t('{input} ist der nächste freie', { input: inputLabel(sw, free[0]) })}
							onOk={() => setLnb(free[0], { satellite: sats.data!.find((s) => !c.lnbs.some((l) => l.satellite === s.position))?.position ?? 192, rotorIndex: sw === 'diseqc-1.2' ? free[0] + 1 : undefined })}
						/>
					)}
				</Group>
			)}
		</Dialog>
	);
}
