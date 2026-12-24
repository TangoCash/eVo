/* HELP: what can be done at the place the user is, and with which keys.
 *
 * The place is a topic id: the focused element's nearest data-help (a
 * screen, an overlay or one part of it sets it), else the screen's name.
 * Ids are paths ("clist/edit"): a topic the texts lack falls back to its
 * parent ("clist"), then to the screen. The texts come from the module
 * help in the interface's language; HELP again, BACK or EXIT close it,
 * UP/DOWN scroll a long one. */
import { useEffect, useRef, useState } from 'react';
import type { HelpTexts, HelpTopic } from '../api/types';
import { useApp } from '../lib/store';
import { getLang, t } from '../lib/i18n';
import type { Screen } from '../lib/store';
import { Layer, Nav } from './Nav';
import { Spinner } from './display';
import './Help.css';

let cache: HelpTexts | null = null;

export function helpTopic(screen: Screen): string {
	// the topmost layer (live TV has nothing focused, the body has the focus)
	let top: HTMLElement | null = null;
	document.querySelectorAll<HTMLElement>('[data-nav-layer]').forEach((l) => {
		if (!top || Number(l.dataset.navLayer) > Number(top.dataset.navLayer)) top = l;
	});
	const el = document.activeElement as HTMLElement | null;
	const own = el && (!top || (top as HTMLElement).contains(el)) ? el.closest<HTMLElement>('[data-help]')?.dataset.help : undefined;
	return own || (top as HTMLElement | null)?.closest<HTMLElement>('[data-help]')?.dataset.help || screen.name;
}

function resolve(texts: HelpTexts, id: string, screen: string): HelpTopic | undefined {
	for (let p = id; p; p = p.includes('/') ? p.slice(0, p.lastIndexOf('/')) : '') if (texts.topics[p]) return texts.topics[p];
	return texts.topics[screen];
}

const ARROW: Record<string, string> = { up: '▲', down: '▼', left: '◀', right: '▶', updown: '▲ ▼', leftright: '◀ ▶', arrows: '▲ ▼ ◀ ▶' };
const LABEL: Record<string, string> = {
	ok: 'OK',
	back: 'EXIT',
	menu: 'MENU',
	info: 'INFO',
	guide: 'EPG',
	help: 'HELP',
	chUp: 'CH +',
	chDown: 'CH −',
	chupdown: 'CH ±',
	volume: 'VOL ±',
	mute: 'MUTE',
	tv: 'TV',
	radio: 'RADIO',
	fav: 'FAV',
	pip: 'PiP',
	pipSwap: 'PiP ⇄',
	playPause: '▶ ❚❚',
	stop: '■',
	rewind: '◀◀',
	forward: '▶▶',
	record: '●',
	power: 'POWER',
	digits: '0 – 9',
	text: 'TEXT',
	audio: 'AUDIO',
	recordings: '≡ R',
	timers: '◷',
	toStart: '|◀◀',
	nextFile: '▶▶|',
};

export function KeyChip({ name }: { name: string }) {
	if (name === 'red' || name === 'green' || name === 'yellow' || name === 'blue') return <span className={`helpkey helpkey--color helpkey--${name}`} />;
	if (name === 'exit') return <span className="helpkey">{t('EXIT halten')}</span>;
	if (name === 'aspect') return <span className="helpkey">{t('Bildformat')}</span>;
	if (name === 'av') return <span className="helpkey">{t('TV halten')}</span>;
	return <span className="helpkey">{ARROW[name] ?? LABEL[name] ?? name.toUpperCase()}</span>;
}

export function HelpOverlay({ topic, onClose }: { topic: string; onClose: () => void }) {
	const app = useApp();
	const [texts, setTexts] = useState<HelpTexts | null>(cache && cache.lang === getLang() ? cache : null);
	const [failed, setFailed] = useState<string>();
	const body = useRef<HTMLDivElement>(null);
	useEffect(() => {
		if (texts) return;
		app.api.help(getLang()).then(
			(h) => setTexts((cache = h)),
			(e) => setFailed(e.message),
		);
	}, [app.api, texts]);

	const screen = app.screen.name;
	const h = texts ? resolve(texts, topic, screen) : undefined;

	return (
		<Layer priority={2000} className="help">
			<Nav
				id="help"
				autoFocus
				className="help__panel"
				role="dialog"
				onAction={(e) => {
					if (e.action === 'help' || e.action === 'back' || e.action === 'exit' || e.action === 'ok') onClose();
					else if ((e.action === 'up' || e.action === 'down') && body.current) body.current.scrollBy({ top: (e.action === 'up' ? -1 : 1) * body.current.clientHeight * 0.4 });
					return true; // the help is modal
				}}
			>
				<div className="help__head">
					<span className="eyebrow">{t('Hilfe')}</span>
					<h2 className="help__title">{h ? h.title : texts ? t('Keine Hilfe für diese Stelle') : ''}</h2>
				</div>
				<div className="help__body" ref={body}>
					{!texts && !failed && <Spinner />}
					{failed && <p className="help__text">{failed}</p>}
					{h?.text && h.text.split('\n\n').map((p, i) => <p key={i} className="help__text">{p}</p>)}
					{h?.keys && h.keys.length > 0 && (
						<>
							<span className="eyebrow help__keys-title">{t('Tasten')}</span>
							<dl className="help__keys">
								{h.keys.map((k, i) => (
									<div key={i} className="help__key">
										<dt>
											{k.keys.map((n) => (
												<KeyChip key={n} name={n} />
											))}
										</dt>
										<dd>{k.text}</dd>
									</div>
								))}
							</dl>
						</>
					)}
				</div>
				<div className="help__foot dim">
					<KeyChip name="help" /> <KeyChip name="back" /> {t('Schließen')}
				</div>
			</Nav>
		</Layer>
	);
}
