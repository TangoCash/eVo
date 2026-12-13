/* Empfang: tuners, channel scan, IPTV. */
import { useEffect, useRef, useState } from 'react';
import { Cable, FolderInput, ListVideo, Radar, Radio, Satellite as SatIcon, Tv, TowerControl } from 'lucide-react';
import type { ScanRequest, ScanStatus, Tuner } from '../../api/types';
import { useApp } from '../../lib/store';
import { useAsync } from '../../lib/hooks';
import { Dialog } from '../../components/Dialog';
import { Button, Row, Select, Toggle } from '../../components/controls';
import { Group } from '../../components/Nav';
import { Badge, Progress } from '../../components/display';
import { TunerSettings, describe, satName } from './TunerSettings';
import { NeutrinoImportDialog } from './NeutrinoImport';
import { dayLabel, hhmm } from '../../lib/format';
import { SGroup, SectionLoad } from './common';

const STATE: Record<Tuner['state'], string> = { idle: 'frei', live: 'Live-TV', recording: 'nimmt auf', pip: 'Bild im Bild', epg: 'liest EPG', scan: 'Suchlauf', off: 'aus' };

export function ReceptionSettings() {
	const app = useApp();
	const tuners = useAsync(() => app.api.tuners(), [app.api]);
	const sats = useAsync(() => app.api.satellites(), [app.api]);
	const [edit, setEdit] = useState<Tuner | null>(null);
	const [scan, setScan] = useState(false);
	const [importing, setImporting] = useState(false);
	const importInfo = useAsync(() => (app.has('channel-lists') ? app.api.neutrinoImportInfo() : Promise.resolve(null)), [app.api]);
	const ii = importInfo.data;

	return (
		<Group id="set-reception" className="sbody">
			{app.has('tuners') && (
			<SectionLoad state={tuners}>
				{(list) => (
					<SGroup title="Tuner" note={list.some((t) => t.fbc) ? "FBC-Links empfangen über die Eingänge ihres Sets: automatisch verbundene teilen sich Satellit, Polarisation und Band mit einem Eingang, Einkabel-Teilnehmer schalten frei." : "Bei durchgeschleiften Tunern teilen sich beide Polarisation und Band — Aufnahmen auf anderen Transpondern sind dann nicht gleichzeitig möglich."}>
						{list.map((t, i) => (
							<Row
								key={t.index}
								id={`tuner-${t.index}`}
								icon={t.types.includes('DVB-S2') ? SatIcon : t.types.includes('DVB-C') ? Cable : TowerControl}
								label={t.name}
								hint={describe(t, list, sats.data)}
								value={
									<span className="svalue">
										<Badge kind={t.state === 'live' ? 'ok' : t.state === 'recording' ? 'rec' : 'plain'}>{STATE[t.state]}</Badge>
										{t.signal && <span className="num dim">{t.signal.locked ? `${t.signal.snr}% SNR` : 'kein Signal'}</span>}
									</span>
								}
								chevron
								autoFocus={i === 0}
								onOk={() => setEdit(t)}
							/>
						))}
					</SGroup>
				)}
			</SectionLoad>
			)}

			<SGroup title="Sender">
				{app.has('scan') && <Row id="scan" icon={Radar} label="Sendersuchlauf" hint="Satellit, Kabel oder Antenne nach Sendern durchsuchen" chevron onOk={() => setScan(true)} />}
				{app.has('iptv') && <Row id="go-iptv" icon={ListVideo} label="IPTV-Playlists" hint="M3U/M3U8 hinzufügen und verwalten" chevron autoFocus={!app.has('tuners')} onOk={() => app.go({ name: 'iptv' })} />}
				{app.has('channel-lists') && (
					<Row
						id="neutrino-import"
						icon={FolderInput}
						label="Von Neutrino übernehmen"
						hint={
							!ii
								? 'Senderlisten, Favoriten und Einstellungen'
								: !ii.available
									? `Keine Senderliste in ${ii.from}`
									: `Senderlisten, Favoriten und Einstellungen · evo hat ${ii.channels} Sender${ii.imported ? `, übernommen ${dayLabel(ii.imported)} ${hhmm(ii.imported)}` : ''}${ii.modified && ii.modified > ii.imported ? ' · Neutrinos Liste ist neuer' : ''}`
						}
						chevron
						disabled={!!ii && !ii.available}
						onOk={() => setImporting(true)}
					/>
				)}
			</SGroup>

			{edit && tuners.data && (
				<TunerSettings
					tuner={edit}
					tuners={tuners.data}
					onClose={() => setEdit(null)}
					onSaved={(t) => {
						setEdit(null);
						tuners.set(tuners.data!.map((x) => (x.index === t.index ? t : x)));
					}}
				/>
			)}
			{importing && (
				<NeutrinoImportDialog
					onClose={() => setImporting(false)}
					onDone={() => {
						importInfo.reload();
						tuners.reload();
					}}
				/>
			)}
			{scan && tuners.data && <ScanDialog tuners={tuners.data} onClose={() => setScan(false)} />}
		</Group>
	);
}

function ScanDialog({ tuners, onClose }: { tuners: Tuner[]; onClose: () => void }) {
	const { api, toast } = useApp();
	const usable = tuners.filter((t) => t.config.mode !== 'off' && t.config.mode !== 'loop');
	const first = usable[0];
	const kindOf = (t?: Tuner): ScanRequest['kind'] => (t?.config.mode === 'cable' ? 'cable' : t?.config.mode === 'terrestrial' ? 'terrestrial' : 'sat');
	const [req, setReq] = useState<ScanRequest>({ tuner: first?.index ?? 0, kind: kindOf(first), satellites: first?.config.lnbs.map((l) => l.satellite), network: true, freeOnly: false, clear: false, region: 'full' });
	const [status, setStatus] = useState<ScanStatus | null>(null);
	const sats = useAsync(() => api.satellites(), [api]);
	const poll = useRef<number>();
	const tuner = tuners.find((t) => t.index === req.tuner);

	useEffect(() => {
		const off = api.subscribe((e) => e.type === 'scan' && setStatus(e.status));
		return () => {
			off();
			window.clearInterval(poll.current);
		};
	}, [api]);

	const start = async () => {
		try {
			setStatus(await api.startScan(req));
			// SSE carries progress; polling covers a lost event stream
			poll.current = window.setInterval(() => api.scanStatus().then(setStatus, () => undefined), 1500);
		} catch (e: any) {
			toast(e.message, 'error');
		}
	};
	const stop = () => api.stopScan().catch((e) => toast(e.message, 'error'));
	useEffect(() => {
		if (status && !status.running) window.clearInterval(poll.current);
	}, [status]);

	const running = !!status?.running;
	const done = status && !status.running;

	return (
		<Dialog
			title="Sendersuchlauf"
			help="settings/reception/scan"
			wide
			onClose={() => (running ? stop() : onClose())}
			footer={
				!status ? (
					<>
						<Button id="sc-cancel" variant="ghost" onOk={onClose}>
							Abbrechen
						</Button>
						<Button id="sc-start" variant="primary" icon={Radar} disabled={!usable.length} onOk={start}>
							Suchlauf starten
						</Button>
					</>
				) : running ? (
					<Button id="sc-stop" variant="danger" autoFocus onOk={stop}>
						Abbrechen
					</Button>
				) : (
					<Button id="sc-done" variant="primary" autoFocus onOk={onClose}>
						Fertig
					</Button>
				)
			}
		>
			{!status ? (
				!usable.length ? (
					<p className="dialog__text">Kein Tuner ist eingerichtet. Zuerst unter „Tuner“ einen Anschluss wählen.</p>
				) : (
					<Group id="scan-fields" className="sdialog" scroll>
						<Select
							id="sc-tuner"
							label="Tuner"
							value={req.tuner}
							options={usable.map((t) => ({ value: t.index, label: t.name }))}
							onChange={(i) => {
								const t = tuners.find((x) => x.index === i);
								setReq((r) => ({ ...r, tuner: i, kind: kindOf(t), satellites: t?.config.lnbs.map((l) => l.satellite) }));
							}}
							autoFocus
						/>
						{req.kind === 'sat' &&
							tuner?.config.lnbs.map((l) => (
								<Toggle
									key={l.satellite}
									id={`sc-sat-${l.satellite}`}
									icon={SatIcon}
									label={satName(sats.data, l.satellite)}
									value={!!req.satellites?.includes(l.satellite)}
									onChange={(on) => setReq((r) => ({ ...r, satellites: on ? [...(r.satellites ?? []), l.satellite] : (r.satellites ?? []).filter((s) => s !== l.satellite) }))}
								/>
							))}
						{req.kind !== 'sat' && (
							<Select
								id="sc-region"
								label="Bereich"
								value={req.region ?? 'full'}
								options={[
									{ value: 'full', label: 'Alle Kanäle' },
									{ value: 'de', label: 'Deutschland' },
									{ value: 'at', label: 'Österreich' },
									{ value: 'ch', label: 'Schweiz' },
								]}
								onChange={(region) => setReq((r) => ({ ...r, region }))}
							/>
						)}
						<Toggle id="sc-nit" label="Netzwerksuche" hint="weitere Transponder aus der NIT übernehmen" value={!!req.network} onChange={(network) => setReq((r) => ({ ...r, network }))} />
						<Toggle id="sc-free" label="Nur unverschlüsselte Sender" value={!!req.freeOnly} onChange={(freeOnly) => setReq((r) => ({ ...r, freeOnly }))} />
						<Toggle id="sc-clear" label="Bisherige Sender ersetzen" hint="sonst werden neue ergänzt, Favoriten bleiben in jedem Fall" value={!!req.clear} onChange={(clear) => setReq((r) => ({ ...r, clear }))} />
					</Group>
				)
			) : (
				<div className="scan">
					<div className="scan__head">
						<span className="scan__pct num">{Math.round(status.progress * 100)}%</span>
						<span className="dim clip">{done ? (status.error ? status.error : 'Suchlauf abgeschlossen') : status.transponder ?? 'Startet…'}</span>
					</div>
					<Progress value={status.progress} />
					<div className="scan__counts">
						<span>
							<Tv /> <b className="num">{status.tv}</b> TV
						</span>
						<span>
							<Radio /> <b className="num">{status.radio}</b> Radio
						</span>
					</div>
					<div className="scan__found">
						{status.found.slice(-12).map((n, i) => (
							<span key={n + i} className="scan__ch">
								{n}
							</span>
						))}
					</div>
				</div>
			)}
		</Dialog>
	);
}
