/* The home screen's tile "Neustart": the restarts, the switch to neutrino and
 * multiboot in one place, as in Settings → System → Ein/Aus. */
import { useState } from 'react';
import { ArrowLeftRight, Layers, RefreshCw, RotateCcw } from 'lucide-react';
import { useApp } from '../lib/store';
import { useAsync } from '../lib/hooks';
import { t } from '../lib/i18n';
import { POWER, type PowerAction } from '../lib/power';
import { MultibootDialog } from '../screens/settings/Multiboot';
import { Button, Row } from './controls';
import { Confirm, Dialog } from './Dialog';
import { Group } from './Nav';
import '../screens/settings/settings.css';

export function PowerMenu({ onClose }: { onClose: () => void }) {
	const app = useApp();
	const info = useAsync(() => app.api.systemInfo(), [app.api]);
	const [ask, setAsk] = useState<PowerAction | null>(null);
	const [boot, setBoot] = useState(false);

	const power = async (a: PowerAction) => {
		setAsk(null);
		try {
			await app.api.system(a);
			app.toast(t(POWER[a].done), 'ok');
			onClose();
		} catch (e: any) {
			app.toast(e.message, 'error');
		}
	};

	return (
		<Dialog
			title={t('Neustart')}
			help="home/power"
			onClose={onClose}
			footer={
				<Button id="pm-close" variant="ghost" onOk={onClose}>
					{t('Schließen')}
				</Button>
			}
		>
			<Group id="pm-rows" className="sdialog">
				<Row id="pm-restart-ui" icon={RotateCcw} label={t('Oberfläche neu starten')} autoFocus onOk={() => setAsk('restart-ui')} />
				<Row id="pm-reboot" icon={RefreshCw} label={t('Receiver neu starten')} onOk={() => setAsk('reboot')} />
				{info.data?.canSwitch && <Row id="pm-neutrino" icon={ArrowLeftRight} label={t('Zu Neutrino wechseln')} onOk={() => setAsk('neutrino')} />}
				{app.has('multiboot') && <Row id="pm-multiboot" icon={Layers} label="Multiboot" hint={t('ein anderes Image starten')} chevron onOk={() => setBoot(true)} />}
			</Group>
			{ask && <Confirm title={t(POWER[ask].title)} text={t(POWER[ask].text)} confirm={t(POWER[ask].confirm)} danger={ask === 'reboot'} onCancel={() => setAsk(null)} onConfirm={() => power(ask)} />}
			{boot && <MultibootDialog onClose={() => setBoot(false)} />}
		</Dialog>
	);
}
