/* Info (screens/settings/Info.tsx): the box, its storage and the modules
 * (on/off after the next restart of the interface). */
import { useEffect } from 'react';
import type { Modules, ModuleStatus, SystemInfo } from '../../api/types';
import { bytes } from '../../lib/format';
import { t } from '../../lib/i18n';
import { Card, Loading, useLoad, type SP } from './common';

const STATE: Record<ModuleStatus['state'], { text: string; cls: string }> = {
	running: { text: 'läuft', cls: 'ok' },
	disabled: { text: 'aus', cls: '' },
	'missing-dependency': { text: 'fehlt etwas', cls: 'err' },
	failed: { text: 'Fehler', cls: 'err' },
	incompatible: { text: 'passt nicht', cls: 'err' },
	duplicate: { text: 'doppelt', cls: 'err' },
	stopped: { text: 'gestoppt', cls: '' },
};

function uptime(s: number): string {
	const m = Math.floor(s / 60);
	const d = Math.floor(m / 1440);
	return `${d > 0 ? d + ' d ' : ''}${Math.floor((m % 1440) / 60)} h ${m % 60} min`;
}

export function InfoSection({ api, notify, fail }: SP) {
	const info = useLoad<SystemInfo>(() => api.systemInfo(), [api]);
	const mods = useLoad<Modules>(() => api.modules(), [api]);
	useEffect(() => api.subscribe((e) => e.type === 'modules' && mods.set({ modules: e.modules, features: e.features })), [api]); // eslint-disable-line react-hooks/exhaustive-deps
	const i = info.data;
	const toggle = (m: ModuleStatus) => {
		const on = m.state === 'disabled';
		const ask = on ? t('{title} einschalten?', { title: m.title }) + '\n' + t('Das Modul wird beim nächsten Neustart der Oberfläche geladen.') : t('{title} ausschalten?', { title: m.title }) + '\n' + t('Was das Modul anbietet, verschwindet nach dem Neustart der Oberfläche.');
		if (!confirm(ask)) return;
		api.setModuleEnabled(m.name, on).then((v) => {
			mods.set(v);
			notify(t('Wirkt nach dem Neustart der Oberfläche'));
		}, fail);
	};
	return (
		<>
			<Card title={t('Gerät')}>
				{!i ? (
					<Loading data={i} />
				) : (
					<dl>
						<dt>{t('Modell')}</dt>
						<dd>{i.model}</dd>
						<dt>Software</dt>
						<dd>{i.version}</dd>
						<dt>{t('Läuft seit')}</dt>
						<dd>{uptime(i.uptime)}</dd>
						<dt>{t('Prozessor')}</dt>
						<dd>{t('{n} % Last', { n: Math.round(i.cpuLoad * 100) })}</dd>
						<dt>{t('Arbeitsspeicher')}</dt>
						<dd>{t('{free} frei von {total}', { free: bytes(i.memFree), total: bytes(i.memTotal) })}</dd>
					</dl>
				)}
			</Card>
			<Card title={t('Speicher')}>
				<ul className="wi-set-list">
					{i?.storage.map((s) => (
						<li key={s.path}>
							<span className="grow">{s.path === '/' ? t('Interner Speicher') : s.path}</span>
							<i className="bar" style={{ width: 120 }}>
								<i style={{ width: `${s.total ? Math.round(((s.total - s.free) / s.total) * 100) : 0}%` }} />
							</i>
							<span className="dim">{t('{free} frei von {total}', { free: bytes(s.free), total: bytes(s.total) })}</span>
						</li>
					))}
				</ul>
			</Card>
			<Card title={t('Module')} wide note={mods.data?.modules.some((m) => m.restartRequired) ? t('Geänderte Module werden beim nächsten Neustart der Oberfläche (System → Ein/Aus) geladen oder entfernt.') : undefined}>
				{!mods.data ? (
					<Loading data={mods.data} />
				) : (
					<ul className="wi-set-list">
						{mods.data.modules.map((m) => {
							const s = STATE[m.state] ?? { text: m.state, cls: '' };
							const on = m.state !== 'disabled';
							return (
								<li key={m.name}>
									<span className="grow">
										<b>{m.title}</b>
										<span className="dim"> · {[m.reason ?? (m.depends.length ? t('braucht {deps}', { deps: m.depends.join(', ') }) : m.name), m.version && `v${m.version}`, m.source !== 'built-in' && 'Plugin'].filter(Boolean).join(' · ')}</span>
									</span>
									{m.restartRequired && <span className="wi-badge accent">{on ? t('wird aus') : t('wird an')}</span>}
									<span className={'wi-badge ' + s.cls}>{t(s.text)}</span>
									<button className="small" onClick={() => toggle(m)}>
										{on ? t('Ausschalten') : t('Einschalten')}
									</button>
								</li>
							);
						})}
					</ul>
				)}
			</Card>
		</>
	);
}
