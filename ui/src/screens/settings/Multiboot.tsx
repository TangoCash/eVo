/* Multiboot: the images in the box's boot slots; OK starts one (module
 * multiboot writes STARTUP, the system module restarts the box). Opened from
 * Settings → System and from the home screen's restart menu. */
import { useState } from 'react';
import { HardDrive, Layers } from 'lucide-react';
import type { MultibootStatus } from '../../api/types';
import { useApp } from '../../lib/store';
import { useAsync } from '../../lib/hooks';
import { t } from '../../lib/i18n';
import { bootMode, hasModes, imageName, modeOptions, slotHint, slotName } from '../../lib/multiboot';
import { Button, Row, Select } from '../../components/controls';
import { Confirm, Dialog } from '../../components/Dialog';
import { Group } from '../../components/Nav';
import { Badge, Spinner } from '../../components/display';

export function MultibootDialog({ onClose }: { onClose: () => void }) {
	const { api, toast } = useApp();
	const st = useAsync(() => api.multiboot(), [api]);
	const [chosen, setChosen] = useState<string | null>(null);
	const [ask, setAsk] = useState<MultibootStatus['slots'][number] | null>(null);
	const b = st.data;

	const start = async (slot: MultibootStatus['slots'][number]) => {
		setAsk(null);
		try {
			st.set(await api.selectSlot(slot.number, slot.modes.length ? bootMode(b!, chosen) : undefined));
			await api.system('reboot');
			toast(t('{image} startet', { image: imageName(slot) }), 'ok');
		} catch (e: any) {
			toast(e.message, 'error');
		}
	};

	return (
		<Dialog
			title="Multiboot"
			help="settings/system/multiboot"
			wide
			onClose={onClose}
			footer={
				<Button id="mb-close" variant="ghost" onOk={onClose}>
					{t('Schließen')}
				</Button>
			}
		>
			{!b ? (
				st.error ? <p className="dialog__text">{st.error.message}</p> : <Spinner />
			) : (
				<Group id="mb-fields" className="sdialog" scroll>
					{b.slots.map((s) => (
						<Row
							key={s.number}
							id={`mb-${s.number}`}
							icon={s.empty ? HardDrive : Layers}
							label={slotName(s)}
							hint={slotHint(s)}
							disabled={s.empty}
							autoFocus={s.number === b.current}
							value={s.number === b.current ? <Badge kind="ok">{t('läuft')}</Badge> : s.number === b.next ? <Badge kind="accent">{t('nächster Start')}</Badge> : undefined}
							chevron={!s.empty}
							onOk={() => setAsk(s)}
						/>
					))}
					{hasModes(b) && <Select id="mb-mode" label="Boxmode" hint={t('gilt für den nächsten Start; jetzt läuft {mode}', { mode: b.mode ?? '–' })} value={bootMode(b, chosen)} options={modeOptions()} onChange={setChosen} />}
				</Group>
			)}
			{ask && b && (
				<Confirm
					title={t('{image} starten?', { image: imageName(ask) })}
					text={`${t('Der Receiver startet neu mit Slot {n}.', { n: ask.number })}${ask.modes.length ? ` Boxmode ${bootMode(b, chosen)}.` : ''} ${t('Laufende Aufnahmen werden beendet.')}`}
					confirm={t('Neu starten')}
					danger
					onCancel={() => setAsk(null)}
					onConfirm={() => start(ask)}
				/>
			)}
		</Dialog>
	);
}
