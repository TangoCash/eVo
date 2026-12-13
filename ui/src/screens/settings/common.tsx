/* Building blocks shared by the settings sections. */
import { useEffect, useRef, useState, type ReactNode } from 'react';
import type { LucideIcon } from 'lucide-react';
import { KeyRound } from 'lucide-react';
import { useApp } from '../../lib/store';
import { useAsync } from '../../lib/hooks';
import { Nav } from '../../components/Nav';
import { Keyboard } from '../../components/Keyboard';
import { ErrorState, Spinner } from '../../components/display';
import { t } from '../../lib/i18n';

/** A settings object from evod with local edits: changes show at once and
 *  are sent after a short pause, so stepping a slider is one request. */
export function useSettings<T extends object, P = Partial<T>>(load: () => Promise<T>, save: (p: P) => Promise<T>, deps: unknown[]) {
	const { toast } = useApp();
	const res = useAsync(load, deps);
	const pending = useRef<any>({});
	const timer = useRef<number>();
	const saver = useRef(save);
	saver.current = save;

	const flush = () => {
		const p = pending.current;
		pending.current = {};
		timer.current = undefined;
		if (!Object.keys(p).length) return;
		saver.current(p).then(
			(v) => res.set(v),
			(e) => {
				toast(t('Nicht gespeichert: {msg}', { msg: e.message }), 'error');
				res.reload();
			},
		);
	};
	// leaving the section still saves what was changed
	useEffect(() => () => {
		if (timer.current) {
			window.clearTimeout(timer.current);
			flush();
		}
	}, []); // eslint-disable-line react-hooks/exhaustive-deps

	const patch = (p: P, local?: Partial<T>) => {
		if (!res.data) return;
		res.set({ ...res.data, ...((local ?? p) as object) } as T);
		pending.current = { ...pending.current, ...p };
		if (timer.current) window.clearTimeout(timer.current);
		timer.current = window.setTimeout(flush, 350);
	};
	return { ...res, patch };
}

export function SectionLoad<T>({ state, children }: { state: { data?: T; error?: Error; reload: () => void }; children: (d: T) => ReactNode }) {
	if (state.error) return <ErrorState error={state.error} onRetry={state.reload} />;
	if (state.data === undefined) return <Spinner />;
	return <>{children(state.data)}</>;
}

export function SGroup({ title, children, note }: { title?: string; children?: ReactNode; note?: ReactNode }) {
	return (
		<section className="sgroup">
			{title && <h3 className="sgroup__title">{title}</h3>}
			{children}
			{note && <p className="sgroup__note">{note}</p>}
		</section>
	);
}

/** A key or password: never shown, only whether one is stored. OK enters a
 *  new one, red removes it. */
export function SecretField({ id, label, hint, icon: Icon = KeyRound, isSet, status, onSet, onClear, disabled }: { id: string; label: ReactNode; hint?: ReactNode; icon?: LucideIcon; isSet: boolean; status?: ReactNode; onSet: (v: string) => void; onClear?: () => void; disabled?: boolean }) {
	const [editing, setEditing] = useState(false);
	return (
		<>
			<Nav
				id={id}
				className="row"
				disabled={disabled}
				onOk={() => setEditing(true)}
				onAction={(e) => {
					if (e.action === 'red' && isSet && onClear) return onClear(), true;
				}}
			>
				<span className="row__icon">
					<Icon strokeWidth={1.8} />
				</span>
				<span className="row__text">
					<span className="row__label">{label}</span>
					{hint && <span className="row__hint">{hint}</span>}
				</span>
				<span className="row__value">
					<span className={`field ${isSet ? '' : 'field--empty'}`}>{status ?? (isSet ? t('•••••••• gespeichert') : t('nicht gesetzt'))}</span>
				</span>
			</Nav>
			{editing && (
				<Keyboard
					title={label}
					value=""
					kind="text"
					onDone={(v) => {
						setEditing(false);
						if (v.trim()) onSet(v.trim());
					}}
					onCancel={() => setEditing(false)}
				/>
			)}
		</>
	);
}

/** label/value pair for read-only facts */
export function Fact({ label, children }: { label: ReactNode; children: ReactNode }) {
	return (
		<div className="fact">
			<span className="fact__label">{label}</span>
			<span className="fact__value">{children}</span>
		</div>
	);
}
