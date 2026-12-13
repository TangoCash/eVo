/* On-screen keyboard for the remote. Digits on the remote type directly;
 * the colour keys are: red delete, green done, yellow shift, blue space. */
import { useState, type ReactNode } from 'react';
import { ArrowBigUp, Check, Delete, Space } from 'lucide-react';
import { Dialog } from './Dialog';
import { Nav } from './Nav';
import { useActions } from '../nav/NavProvider';
import { ColorKeys } from './ColorKeys';
import { t } from '../lib/i18n';
import './Keyboard.css';

const LAYOUTS: Record<string, string[][]> = {
	text: [
		['1', '2', '3', '4', '5', '6', '7', '8', '9', '0', 'ß'],
		['q', 'w', 'e', 'r', 't', 'z', 'u', 'i', 'o', 'p', 'ü'],
		['a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', 'ö', 'ä'],
		['y', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '-', '_'],
	],
	url: [
		['1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '/'],
		['q', 'w', 'e', 'r', 't', 'z', 'u', 'i', 'o', 'p', ':'],
		['a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', '?', '='],
		['y', 'x', 'c', 'v', 'b', 'n', 'm', '.', '-', '_', '&'],
	],
	ip: [
		['1', '2', '3'],
		['4', '5', '6'],
		['7', '8', '9'],
		['.', '0', ':'],
	],
	number: [
		['1', '2', '3'],
		['4', '5', '6'],
		['7', '8', '9'],
		['-', '0', '.'],
	],
};

const URL_SNIPPETS = ['https://', 'http://', '.m3u', '.m3u8', '.com', '.de', 'www.', '/'];

export function Keyboard({ title, value, kind, onDone, onCancel }: { title: ReactNode; value: string; kind: 'text' | 'url' | 'ip' | 'number'; onDone: (v: string) => void; onCancel: () => void }) {
	const [text, setText] = useState(value);
	const [shift, setShift] = useState(false);
	const rows = LAYOUTS[kind];
	const type = (s: string) => {
		setText((t) => t + (shift ? s.toUpperCase() : s));
		if (shift) setShift(false);
	};
	const del = () => setText((t) => t.slice(0, -1));

	useActions((e) => {
		if (e.action === 'digit') return type(String(e.digit)), true;
		if (e.action === 'red') return del(), true;
		if (e.action === 'green') return onDone(text), true;
		if (e.action === 'yellow' && kind !== 'ip' && kind !== 'number') return setShift((s) => !s), true;
		if (e.action === 'blue' && kind === 'text') return type(' '), true;
	});

	const small = kind === 'ip' || kind === 'number';
	return (
		<Dialog title={title} onClose={onCancel} wide={!small} narrow={small} help="keyboard">
			<div className="kb__display">
				<span className="kb__text">{text}</span>
				<span className="kb__caret" />
			</div>
			<div className={`kb ${small ? 'kb--small' : ''}`}>
				{rows.map((r, y) => (
					<div className="kb__row" key={y} data-nav-group={`kb-row-${y}`}>
						{r.map((k, x) => (
							<Nav key={k} id={`k-${y}-${x}`} className="kb__key" autoFocus={y === 0 && x === 0} onOk={() => type(k)}>
								{shift ? k.toUpperCase() : k}
							</Nav>
						))}
					</div>
				))}
				<div className="kb__row kb__row--actions" data-nav-group="kb-actions">
					{!small && (
						<Nav id="k-shift" className={`kb__key kb__key--wide ${shift ? 'kb__key--on' : ''}`} onOk={() => setShift((s) => !s)}>
							<ArrowBigUp />
						</Nav>
					)}
					{kind === 'text' && (
						<Nav id="k-space" className="kb__key kb__key--space" onOk={() => type(' ')}>
							<Space />
						</Nav>
					)}
					<Nav id="k-del" className="kb__key kb__key--wide" onOk={del}>
						<Delete />
					</Nav>
					<Nav id="k-done" className="kb__key kb__key--wide kb__key--done" onOk={() => onDone(text)}>
						<Check />
						<span>{t('Fertig')}</span>
					</Nav>
				</div>
				{kind === 'url' && (
					<div className="kb__row kb__row--snippets" data-nav-group="kb-snippets">
						{URL_SNIPPETS.map((s) => (
							<Nav key={s} id={`snip-${s}`} className="kb__key kb__key--snippet" onOk={() => setText((t) => t + s)}>
								{s}
							</Nav>
						))}
					</div>
				)}
			</div>
			<ColorKeys red={t('Löschen')} green={t('Fertig')} yellow={small ? undefined : t('Groß/klein')} blue={kind === 'text' ? t('Leerzeichen') : undefined} />
		</Dialog>
	);
}
