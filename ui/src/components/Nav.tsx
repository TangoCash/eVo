/* The focusable primitive every interactive element is built on. */
import { forwardRef, useEffect, useImperativeHandle, useRef, type CSSProperties, type ReactNode } from 'react';
import type { ActionEvent } from '../nav/keys';
import { ACTION_EVENT } from '../nav/NavProvider';

export interface NavProps {
	id?: string;
	className?: string;
	style?: CSSProperties;
	children?: ReactNode;
	autoFocus?: boolean;
	disabled?: boolean;
	/** OK on the remote, click with a mouse */
	onOk?: () => void;
	/** any other action while focused; return true when handled */
	onAction?: (e: ActionEvent) => boolean | void;
	onFocus?: () => void;
	onBlur?: () => void;
	title?: string;
	role?: string;
}

export const Nav = forwardRef<HTMLDivElement, NavProps>(function Nav(
	{ id, className, style, children, autoFocus, disabled, onOk, onAction, onFocus, onBlur, title, role },
	outer,
) {
	const ref = useRef<HTMLDivElement>(null);
	useImperativeHandle(outer, () => ref.current!);
	const handlers = useRef({ onOk, onAction });
	handlers.current = { onOk, onAction };

	useEffect(() => {
		const el = ref.current!;
		const fn = (e: Event) => {
			const ce = e as CustomEvent<ActionEvent>;
			if (el.hasAttribute('data-nav-disabled')) return;
			const { onOk: ok, onAction: act } = handlers.current;
			if (act && act(ce.detail) === true) return ce.preventDefault();
			if (ce.detail.action === 'ok' && ok) {
				ok();
				ce.preventDefault();
			}
		};
		el.addEventListener(ACTION_EVENT, fn);
		return () => el.removeEventListener(ACTION_EVENT, fn);
	}, []);

	return (
		<div
			ref={ref}
			className={className}
			style={style}
			role={role ?? 'button'}
			title={title}
			tabIndex={-1}
			data-nav=""
			data-nav-id={id}
			data-nav-autofocus={autoFocus ? '' : undefined}
			data-nav-disabled={disabled ? '' : undefined}
			aria-disabled={disabled || undefined}
			onClick={() => !disabled && handlers.current.onOk?.()}
			onFocus={onFocus}
			onBlur={onBlur}
			onMouseEnter={(e) => (e.currentTarget as HTMLElement).focus({ preventScroll: true })}
		>
			{children}
		</div>
	);
});

/* a layer: page, overlay or dialog; the topmost one owns the focus.
   help: its topic for the HELP key (components/Help.tsx) */
export function Layer({ priority = 0, className, children, style, help }: { priority?: number; className?: string; children: ReactNode; style?: CSSProperties; help?: string }) {
	return (
		<div data-nav-layer={priority} className={className} style={style} data-help={help}>
			{children}
		</div>
	);
}

/* a group of focusables (row, list, menu) with focus memory */
export function Group({ id, className, children, scroll, style }: { id: string; className?: string; children: ReactNode; scroll?: boolean; style?: CSSProperties }) {
	return (
		<div data-nav-group={id} data-nav-scroll={scroll ? '' : undefined} className={className} style={style}>
			{children}
		</div>
	);
}
