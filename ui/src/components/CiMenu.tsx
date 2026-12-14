/* The menus and questions of a CI module (EN 50221 MMI), over everything:
 * opened from Einstellungen → Entschlüsselung, or by the CAM itself (a
 * message on a channel it cannot descramble, a PIN question). OK picks an
 * entry, BACK goes a level up (menu_answ 0), EXIT closes the menu. A
 * question gets the on-screen keyboard (digits when the CAM wants a PIN). */
import { useEffect, useState } from 'react';
import type { CiSlot } from '../api/types';
import { useApp } from '../lib/store';
import { t } from '../lib/i18n';
import { Dialog } from './Dialog';
import { Keyboard } from './Keyboard';
import { Button, Row } from './controls';
import { Group } from './Nav';

export function CiMenu() {
	const app = useApp();
	const [slots, setSlots] = useState<CiSlot[]>([]);
	const hasCi = app.has('ci');
	useEffect(() => {
		if (!hasCi) return;
		app.api.ciSlots().then(setSlots, () => undefined);
		return app.api.subscribe((e) => e.type === 'ci' && setSlots(e.slots));
	}, [app.api, hasCi]);
	const s = slots.find((x) => x.mmi);
	if (!s?.mmi) return null;
	const m = s.mmi;
	const done = (p: Promise<CiSlot[]>) => p.then(setSlots, (err) => app.toast(err.message, 'error'));

	if (m.type === 'enquiry')
		return (
			<Keyboard
				title={m.text || t('Eingabe für das CI-Modul')}
				value=""
				kind={m.blind ? 'number' : 'text'}
				onCancel={() => done(app.api.ciEnquiry(s.slot, null))}
				onDone={(v) => done(app.api.ciEnquiry(s.slot, v))}
			/>
		);

	return (
		<Dialog
			title={m.title || s.name || t('CI-Modul')}
			help="ci/menu"
			onClose={() => done(app.api.ciAction(s.slot, 'close'))}
			onAction={(e) => {
				// BACK: a level up in the CAM's menu; EXIT closes it (the Dialog)
				if (e.action === 'back') return done(app.api.ciAnswer(s.slot, 0)), true;
				return false;
			}}
			footer={
				<Button id="ci-back" variant="ghost" onOk={() => done(app.api.ciAnswer(s.slot, 0))}>
					{m.type === 'list' ? t('OK') : t('Zurück')}
				</Button>
			}
		>
			<Group id="ci-menu" className="sdialog" scroll>
				{m.subtitle && <p className="muted">{m.subtitle}</p>}
				{m.type === 'menu'
					? m.items.map((it, i) => <Row key={`${i}-${it}`} id={`ci-item-${i}`} label={it} autoFocus={i === 0} onOk={() => done(app.api.ciAnswer(s.slot, i + 1))} />)
					: m.items.map((it, i) => <p key={`${i}-${it}`}>{it}</p>)}
				{m.bottom && <p className="dim">{m.bottom}</p>}
			</Group>
		</Dialog>
	);
}
