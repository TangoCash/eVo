/* Speicherort: one directory for the guide, the logos and the film
 * information (module storage); a change takes the files along. */
import { useState } from 'react';
import { HardDrive } from 'lucide-react';
import { useApp } from '../../lib/store';
import { useAsync } from '../../lib/hooks';
import { t } from '../../lib/i18n';
import { OTHER_DIR, storageHint, storageOptions } from '../../lib/storage';
import { Row, Select } from '../../components/controls';
import { Keyboard } from '../../components/Keyboard';
import { SGroup, SectionLoad } from './common';

export function StorageGroup() {
	const app = useApp();
	const st = useAsync(() => app.api.storage(), [app.api]);
	const [path, setPath] = useState(false);
	const [moving, setMoving] = useState(false);

	const move = async (dir: string) => {
		if (moving || dir === st.data?.dir) return;
		setMoving(true);
		try {
			st.set(await app.api.setStorage(dir));
			app.toast(t('Daten verlegt'), 'ok');
		} catch (e: any) {
			app.toast(e.message, 'error');
			st.reload();
		}
		setMoving(false);
	};

	return (
		<SGroup title={t('Speicherort')} note={t('TV-Programm, Senderlogos sowie Film- und Serieninfos liegen zusammen in diesem Verzeichnis; vorhandene Daten ziehen mit um.')}>
			<SectionLoad state={st}>
				{(s) =>
					moving ? (
						<Row id="sys-storage" icon={HardDrive} label={t('Daten ablegen auf')} hint={t('Daten werden verlegt …')} value={<span className="spin dim">…</span>} />
					) : (
						<Select id="sys-storage" icon={HardDrive} label={t('Daten ablegen auf')} hint={storageHint(s)} value={s.dir} options={storageOptions(s)} onChange={(v) => (v === OTHER_DIR ? setPath(true) : move(v))} />
					)
				}
			</SectionLoad>
			{path && (
				<Keyboard
					title={t('Verzeichnis auf einem Datenträger')}
					value={st.data?.dir || st.data?.options[0]?.path || '/media/'}
					kind="url"
					onCancel={() => setPath(false)}
					onDone={(v) => {
						setPath(false);
						move(v.trim());
					}}
				/>
			)}
		</SGroup>
	);
}
