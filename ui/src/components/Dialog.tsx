import { useEffect, useLayoutEffect, useState, type ReactNode } from 'react';
import { createPortal } from 'react-dom';
import { useActions, type ActionHandler } from '../nav/NavProvider';
import type { Action } from '../nav/keys';
import { restoreFocus } from '../nav/spatial';
import { Button } from './controls';
import { t } from '../lib/i18n';
import './Dialog.css';

let depth = 0;

/* stacked dialogs: the newest has the highest layer priority */
function useLayerPriority(): number {
	const [prio] = useState(() => 100 + ++depth);
	useEffect(() => () => void depth--, []);
	return prio;
}

/* a modal layer above everything; BACK and EXIT close it */
/* help: the topic for the HELP key (components/Help.tsx) */
export function Dialog({ title, children, onClose, narrow, wide, footer, onAction, help = 'dialog' }: { title?: ReactNode; children: ReactNode; onClose: () => void; narrow?: boolean; wide?: boolean; footer?: ReactNode; onAction?: ActionHandler; help?: string }) {
	useActions((e) => {
		if (onAction?.(e) === true) return true;
		if (e.action === 'back' || e.action === 'exit') {
			onClose();
			return true;
		}
		// nothing below a dialog acts while it is open
		return e.action !== 'volUp' && e.action !== 'volDown' && e.action !== 'mute';
	});
	const prio = useLayerPriority();
	// closing returns the focus to where the dialog was opened from (the
	// layer below would otherwise fall back to its autofocus element)
	useLayoutEffect(() => {
		const opener = document.activeElement as HTMLElement | null;
		return () => {
			restoreFocus(opener);
		};
	}, []);
	return createPortal(
		<div className="dialog-backdrop" data-nav-layer={prio} data-help={help}>
			<div className={`dialog ${narrow ? 'dialog--narrow' : ''} ${wide ? 'dialog--wide' : ''}`} role="dialog">
				{title && <h2 className="dialog__title">{title}</h2>}
				<div className="dialog__body">{children}</div>
				{footer && <div className="dialog__footer" data-nav-group="dialog-footer">{footer}</div>}
			</div>
		</div>,
		document.body,
	);
}

/* `confirmAction`: a key that confirms as well (POWER for the standby question) */
export function Confirm({ title, text, confirm = 'OK', danger, confirmAction, onConfirm, onCancel }: { title: ReactNode; text?: ReactNode; confirm?: string; danger?: boolean; confirmAction?: Action; onConfirm: () => void; onCancel: () => void }) {
	return (
		<Dialog
			title={title}
			onClose={onCancel}
			onAction={confirmAction ? (e) => (e.action === confirmAction ? (onConfirm(), true) : false) : undefined}
			narrow
			footer={
				<>
					<Button id="cancel" onOk={onCancel} autoFocus>
						{t('Abbrechen')}
					</Button>
					<Button id="confirm" variant={danger ? 'danger' : 'primary'} onOk={onConfirm}>
						{confirm}
					</Button>
				</>
			}
		>
			{text && <p className="dialog__text">{text}</p>}
		</Dialog>
	);
}
