/* Key dispatch.
 *
 * A key becomes an action — keyboard events through keys.ts, the raw input
 * events evo-browser hands on through remote.ts — and goes, in this order, to
 *   1. the focused element and its ancestors, as the DOM event 'evo-action'
 *      (components listen with useElementAction / onAction props);
 *   2. the spatial engine, for arrows;
 *   3. the handlers registered with useActions, newest first (screens and
 *      overlays register while they are mounted).
 * Whoever handles it returns true / calls preventDefault and it stops there.
 */
import { createContext, useContext, useEffect, useRef, type ReactNode } from 'react';
import { toAction, type Action, type ActionEvent } from './keys';
import { installRemote } from './remote';
import { ensureFocus, move } from './spatial';

export type ActionHandler = (e: ActionEvent) => boolean | void;

interface Registry {
	push(h: { current: ActionHandler }, global: boolean): () => void;
}

const NavContext = createContext<Registry | null>(null);

export const ACTION_EVENT = 'evo-action';

export function NavProvider({ children }: { children: ReactNode }) {
	const stack = useRef<{ current: ActionHandler }[]>([]);
	const globals = useRef<{ current: ActionHandler }[]>([]);
	const registry = useRef<Registry>({
		push(h, global) {
			const list = global ? globals.current : stack.current;
			list.push(h);
			return () => {
				const i = list.lastIndexOf(h);
				if (i >= 0) list.splice(i, 1);
			};
		},
	});

	useEffect(() => {
		const dispatch = (ev: ActionEvent) => {
			const target = (document.activeElement as HTMLElement) || document.body;
			const de = new CustomEvent<ActionEvent>(ACTION_EVENT, { detail: ev, bubbles: true, cancelable: true });
			if (!target.dispatchEvent(de)) return;

			if (ev.action === 'up' || ev.action === 'down' || ev.action === 'left' || ev.action === 'right') {
				if (move(ev.action)) return;
			}
			for (let i = stack.current.length - 1; i >= 0; --i) {
				if (stack.current[i].current(ev) === true) return;
			}
			for (let i = globals.current.length - 1; i >= 0; --i) {
				if (globals.current[i].current(ev) === true) return;
			}
		};
		const onKey = (ke: KeyboardEvent) => {
			const ev = toAction(ke);
			if (!ev) return;
			ke.preventDefault();
			ke.stopPropagation();
			dispatch(ev);
		};
		window.addEventListener('keydown', onKey, true);
		const removeRemote = installRemote(dispatch);

		// keep a focus on the topmost layer whatever mounts or unmounts
		let pending = 0;
		const check = () => {
			pending = 0;
			ensureFocus();
		};
		const mo = new MutationObserver(() => {
			if (!pending) pending = requestAnimationFrame(check);
		});
		mo.observe(document.body, { childList: true, subtree: true, attributes: true, attributeFilter: ['data-nav-layer', 'data-nav-disabled'] });
		requestAnimationFrame(check);
		return () => {
			window.removeEventListener('keydown', onKey, true);
			removeRemote();
			mo.disconnect();
		};
	}, []);

	return <NavContext.Provider value={registry.current}>{children}</NavContext.Provider>;
}

/* registers a handler for actions nothing focused took; the newest
   registration is asked first. React runs a child's effects before its
   parent's, so something mounted together with its parent is asked after
   it: an overlay opened later is asked first. `global` handlers (the app
   shell) are asked only after every other one. */
export function useActions(handler: ActionHandler, active = true, global = false) {
	const reg = useContext(NavContext);
	const ref = useRef(handler);
	ref.current = handler;
	useEffect(() => {
		if (!reg || !active) return;
		return reg.push(ref, global);
	}, [reg, active, global]);
}

/* attaches an action listener to an element ref */
export function useElementAction<T extends HTMLElement>(handler: (e: ActionEvent) => boolean | void) {
	const ref = useRef<T>(null);
	const h = useRef(handler);
	h.current = handler;
	useEffect(() => {
		const el = ref.current;
		if (!el) return;
		const fn = (e: Event) => {
			const ce = e as CustomEvent<ActionEvent>;
			if (h.current(ce.detail) === true) ce.preventDefault();
		};
		el.addEventListener(ACTION_EVENT, fn);
		return () => el.removeEventListener(ACTION_EVENT, fn);
	}, []);
	return ref;
}

export type { Action, ActionEvent };
