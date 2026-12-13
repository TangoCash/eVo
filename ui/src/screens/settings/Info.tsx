/* Info: the receiver, its storage, evod's modules (switchable, see
 * docs/MODULES.md) and the notices of the data sources. */
import { useState } from 'react';
import { HardDrive, Puzzle } from 'lucide-react';
import type { ModuleStatus } from '../../api/types';
import { useApp } from '../../lib/store';
import { useAsync } from '../../lib/hooks';
import { Row } from '../../components/controls';
import { Group } from '../../components/Nav';
import { Badge, Progress } from '../../components/display';
import { Confirm } from '../../components/Dialog';
import { bytes } from '../../lib/format';
import { Fact, SGroup, SectionLoad } from './common';

const STATE: Record<ModuleStatus['state'], { text: string; kind: 'ok' | 'warn' | 'error' | 'plain' }> = {
	running: { text: 'läuft', kind: 'ok' },
	disabled: { text: 'aus', kind: 'plain' },
	'missing-dependency': { text: 'fehlt etwas', kind: 'warn' },
	failed: { text: 'Fehler', kind: 'error' },
	incompatible: { text: 'passt nicht', kind: 'error' },
	duplicate: { text: 'doppelt', kind: 'warn' },
	stopped: { text: 'gestoppt', kind: 'plain' },
};

function uptime(sec: number) {
	const d = Math.floor(sec / 86400);
	const h = Math.floor((sec % 86400) / 3600);
	const m = Math.floor((sec % 3600) / 60);
	return d ? `${d} T ${h} Std` : h ? `${h} Std ${m} Min` : `${m} Min`;
}

export function InfoSection() {
	const app = useApp();
	const info = useAsync(() => app.api.systemInfo(), [app.api]);
	const [toggle, setToggle] = useState<ModuleStatus | null>(null);
	const mods = app.modules;

	const setEnabled = async (m: ModuleStatus, on: boolean) => {
		setToggle(null);
		try {
			app.setModules(await app.api.setModuleEnabled(m.name, on));
			app.toast(`${m.title}: ${on ? 'an' : 'aus'} nach dem Neustart der Oberfläche`, 'ok');
		} catch (e: any) {
			app.toast(e.message, 'error');
		}
	};

	return (
		<Group id="set-info" className="sbody">
			<SectionLoad state={info}>
				{(i) => (
					<>
						<SGroup title="Receiver">
							<div className="facts">
								<Fact label="Modell">{i.model}</Fact>
								<Fact label="Software">{i.version}</Fact>
								<Fact label="Läuft seit">{uptime(i.uptime)}</Fact>
								<Fact label="Prozessor">{Math.round(i.cpuLoad * 100)} % Last</Fact>
								<Fact label="Arbeitsspeicher">
									{bytes(i.memTotal - i.memFree)} von {bytes(i.memTotal)}
								</Fact>
								<Fact label="Oberfläche">{app.api.kind === 'mock' ? 'Testdaten' : 'evod'}</Fact>
							</div>
						</SGroup>
						<SGroup title="Speicher">
							{i.storage.map((s, k) => (
								<Row
									key={s.path}
									id={`st-${s.path}`}
									icon={HardDrive}
									label={s.path === '/' ? 'Interner Speicher' : s.path}
									hint={`${bytes(s.free)} frei von ${bytes(s.total)}`}
									value={
										<span className="smeter">
											<Progress value={1 - s.free / s.total} />
										</span>
									}
									autoFocus={k === 0}
								/>
							))}
						</SGroup>
					</>
				)}
			</SectionLoad>

			{mods && (
				<SGroup title="Module" note={mods.modules.some((m) => m.restartRequired) ? 'Geänderte Module werden beim nächsten Neustart der Oberfläche (System → Ein/Aus) geladen oder entfernt.' : 'OK schaltet ein Modul an oder aus. Was ein Modul braucht, steht in seiner Zeile.'}>
					{mods.modules.map((m) => {
						const s = STATE[m.state];
						const on = m.state !== 'disabled';
						return (
							<Row
								key={m.name}
								id={`mod-${m.name}`}
								icon={Puzzle}
								label={m.title}
								hint={[m.reason ?? (m.depends.length ? `braucht ${m.depends.join(', ')}` : m.name), m.version && `v${m.version}`, m.source !== 'built-in' && 'Plugin'].filter(Boolean).join(' · ')}
								value={
									<span className="svalue">
										{m.restartRequired && <Badge kind="accent">{on ? 'wird aus' : 'wird an'}</Badge>}
										<Badge kind={s.kind}>{s.text}</Badge>
									</span>
								}
								onOk={() => setToggle(m)}
							/>
						);
					})}
				</SGroup>
			)}

			<SGroup title="Datenquellen">
				<p className="attribution">Film- und Serieninfos: TMDB (themoviedb.org) und TheTVDB (thetvdb.com). Diese Funktion verwendet die TMDB-API, ist aber von TMDB weder unterstützt noch zertifiziert. Informationen von TheTVDB.com werden unter deren Bedingungen verwendet.</p>
			</SGroup>

			{toggle && (
				<Confirm
					title={`${toggle.title} ${toggle.state === 'disabled' ? 'einschalten' : 'ausschalten'}?`}
					text={toggle.state === 'disabled' ? 'Das Modul wird beim nächsten Neustart der Oberfläche geladen.' : 'Was das Modul anbietet, verschwindet nach dem Neustart der Oberfläche; Module, die es brauchen, starten dann nicht.'}
					confirm={toggle.state === 'disabled' ? 'Einschalten' : 'Ausschalten'}
					danger={toggle.state !== 'disabled'}
					onCancel={() => setToggle(null)}
					onConfirm={() => setEnabled(toggle, toggle.state === 'disabled')}
				/>
			)}
		</Group>
	);
}
