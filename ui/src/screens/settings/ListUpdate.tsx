/* Empfang → "Senderlisten aus dem Internet": ready-made lists per satellite
 * (module listupdate), added to evo's or in place of those satellites'
 * channels. */
import { useEffect } from 'react';
import { Download, Satellite as SatIcon } from 'lucide-react';
import type { ListUpdateStatus, Satellite } from '../../api/types';
import { useApp } from '../../lib/store';
import { useAsync } from '../../lib/hooks';
import { listDate, listPositionHint, listUpdateResult } from '../../lib/listUpdate';
import { Dialog } from '../../components/Dialog';
import { Button, Toggle } from '../../components/controls';
import { Group } from '../../components/Nav';
import { satName } from './TunerSettings';
import { t } from '../../lib/i18n';

export function ListUpdateDialog({ sats, onClose }: { sats?: Satellite[]; onClose: () => void }) {
	const { api, toast } = useApp();
	const st = useAsync(() => api.listUpdate(), [api]);
	const s = st.data;
	useEffect(() => api.subscribe((e) => e.type === 'listupdate' && st.reload()), [api]); // eslint-disable-line react-hooks/exhaustive-deps

	const run = (f: () => Promise<ListUpdateStatus>) => f().then(st.set, (e) => toast(e.message, 'error'));
	const chosen = s?.positions.filter((p) => p.selected).map((p) => p.id) ?? [];
	const choose = (id: string, on: boolean) => run(() => api.setListUpdate({ positions: on ? [...chosen, id] : chosen.filter((x) => x !== id) }));
	const installing = s?.busy === 'install';

	return (
		<Dialog
			title={t('Senderlisten aus dem Internet')}
			help="settings/reception/lists"
			wide
			onClose={onClose}
			footer={
				<>
					<Button id="lu-close" variant="ghost" onOk={onClose}>
						{t('Schließen')}
					</Button>
					<Button id="lu-install" variant="primary" icon={Download} disabled={!chosen.length || !!s?.busy} onOk={() => run(() => api.installListUpdate())}>
						{installing ? t('Lädt …') : t('Listen laden')}
					</Button>
				</>
			}
		>
			<p className="dialog__text muted">
				{!s
					? st.error
						? st.error.message
						: '…'
					: s.error
						? s.error
						: installing
							? t('Die Senderlisten werden geladen …')
							: s.result
								? listUpdateResult(s.result)
								: s.busy && !s.positions.length
									? t('Sieht nach, welche Listen es gibt …')
									: `${t('Fertige Listen von {source}', { source: s.source })}${s.date ? ` · ${t('Stand {date}', { date: listDate(s.date) })}` : ''}`}
			</p>
			{!!s?.positions.length && (
				<Group id="lu-fields" className="sdialog" scroll>
					{s.positions.map((p, i) => (
						<Toggle
							key={p.id}
							id={`lu-${p.id}`}
							icon={SatIcon}
							label={p.position === undefined ? p.id : satName(sats, p.position)}
							hint={listPositionHint(p)}
							value={p.selected}
							disabled={installing}
							autoFocus={i === 0}
							onChange={(on) => choose(p.id, on)}
						/>
					))}
					<Toggle
						id="lu-replace"
						label={t('Bisherige Sender ersetzen')}
						hint={t('nur die der gewählten Satelliten; sonst werden neue ergänzt. Favoriten und eigene Listen bleiben')}
						value={s.mode === 'replace'}
						disabled={installing}
						onChange={(on) => run(() => api.setListUpdate({ mode: on ? 'replace' : 'merge' }))}
					/>
				</Group>
			)}
		</Dialog>
	);
}
