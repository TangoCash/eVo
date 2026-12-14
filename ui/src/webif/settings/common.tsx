/* Building blocks of the web interface's settings (webif/Settings.tsx):
 * plain form controls, mouse and keyboard. A change is sent at once (a
 * range or a text when it is let go of), the answer replaces the shown
 * settings. */
import { useCallback, useEffect, useState, type ReactNode } from 'react';
import type { Backend } from '../../api/backend';
import { t } from '../../lib/i18n';

/** what every settings section gets */
export interface SP {
	api: Backend;
	notify: (s: string, error?: boolean) => void;
	fail: (e: unknown) => void;
	/** a running module offers one of these features */
	has: (...features: string[]) => boolean;
}

/** something loaded from the box: data undefined while loading, null when it failed */
export function useLoad<T>(load: () => Promise<T>, deps: unknown[]) {
	const [data, setData] = useState<T | null | undefined>(undefined);
	const reload = useCallback(
		() =>
			load().then(
				(d) => setData(d),
				() => setData(null),
			),
		deps, // eslint-disable-line react-hooks/exhaustive-deps
	);
	useEffect(() => {
		reload();
	}, [reload]);
	return { data, set: setData, reload };
}

/** a settings object: patch sends the change and shows the box's answer */
export function useSettingsObj<T, P = Partial<T>>(load: () => Promise<T>, save: (p: P) => Promise<T>, fail: (e: unknown) => void, deps: unknown[]) {
	const l = useLoad(load, deps);
	const patch = (p: P, local?: Partial<T>) => {
		if (l.data) l.set({ ...l.data, ...((local ?? p) as object) } as T);
		return save(p).then(
			(v) => l.set(v),
			(e) => {
				fail(e);
				l.reload();
			},
		);
	};
	return { ...l, patch };
}

export function Card({ title, note, children, wide }: { title?: ReactNode; note?: ReactNode; children?: ReactNode; wide?: boolean }) {
	return (
		<section className={'wi-card wi-set' + (wide ? ' wide' : '')}>
			{title && <h2>{title}</h2>}
			{children}
			{note && <p className="wi-set__note dim">{note}</p>}
		</section>
	);
}

/** a row: what it is (and a hint) on the left, the control on the right */
export function Field({ label, hint, children }: { label: ReactNode; hint?: ReactNode; children: ReactNode }) {
	return (
		<div className="wi-field">
			<div className="wi-field__label">
				{label}
				{hint && <small className="dim">{hint}</small>}
			</div>
			<div className="wi-field__ctl">{children}</div>
		</div>
	);
}

export interface Opt<T> {
	value: T;
	label: string;
}

export function SelectField<T extends string | number>({ label, hint, value, options, onChange, disabled }: { label: ReactNode; hint?: ReactNode; value: T; options: Opt<T>[]; onChange: (v: T) => void; disabled?: boolean }) {
	const known = options.some((o) => o.value === value);
	return (
		<Field label={label} hint={hint}>
			<select
				value={String(value)}
				disabled={disabled}
				onChange={(e) => {
					const o = options.find((x) => String(x.value) === e.target.value);
					if (o) onChange(o.value);
				}}
			>
				{!known && <option value={String(value)}>{String(value)}</option>}
				{options.map((o) => (
					<option key={String(o.value)} value={String(o.value)}>
						{o.label}
					</option>
				))}
			</select>
		</Field>
	);
}

export function ToggleField({ label, hint, value, onChange, disabled }: { label: ReactNode; hint?: ReactNode; value: boolean; onChange: (v: boolean) => void; disabled?: boolean }) {
	return (
		<Field label={label} hint={hint}>
			<label className="wi-switch">
				<input type="checkbox" checked={value} disabled={disabled} onChange={(e) => onChange(e.target.checked)} />
				<i />
			</label>
		</Field>
	);
}

/** a range: shown while moved, sent when let go of */
export function RangeField({ label, hint, value, min, max, step = 1, unit = '', onChange }: { label: ReactNode; hint?: ReactNode; value: number; min: number; max: number; step?: number; unit?: string; onChange: (v: number) => void }) {
	const [v, setV] = useState(value);
	useEffect(() => setV(value), [value]);
	const commit = () => v !== value && onChange(v);
	return (
		<Field label={label} hint={hint}>
			<span className="wi-range">
				<input type="range" min={min} max={max} step={step} value={v} onChange={(e) => setV(Number(e.target.value))} onPointerUp={commit} onKeyUp={commit} onBlur={commit} />
				<span className="dim num">
					{v}
					{unit}
				</span>
			</span>
		</Field>
	);
}

/** a text: sent with Enter or when the field is left */
export function TextField({ label, hint, value, onChange, placeholder, type = 'text', disabled, width }: { label: ReactNode; hint?: ReactNode; value: string; onChange: (v: string) => void; placeholder?: string; type?: 'text' | 'password' | 'url' | 'number'; disabled?: boolean; width?: string }) {
	const [v, setV] = useState(value);
	useEffect(() => setV(value), [value]);
	const commit = () => v !== value && onChange(v);
	return (
		<Field label={label} hint={hint}>
			<input className="wi-input" style={width ? { width } : undefined} type={type} value={v} placeholder={placeholder} disabled={disabled} onChange={(e) => setV(e.target.value)} onBlur={commit} onKeyDown={(e) => e.key === 'Enter' && commit()} />
		</Field>
	);
}

/** a modal over the page; Esc and the backdrop close it */
export function Modal({ title, onClose, children, footer, wide }: { title: ReactNode; onClose: () => void; children: ReactNode; footer?: ReactNode; wide?: boolean }) {
	useEffect(() => {
		const k = (e: KeyboardEvent) => e.key === 'Escape' && onClose();
		window.addEventListener('keydown', k);
		return () => window.removeEventListener('keydown', k);
	}, [onClose]);
	return (
		<div className="wi-modal" onClick={(e) => e.target === e.currentTarget && onClose()}>
			<div className={'wi-modal__box wi-set-modal' + (wide ? ' wide' : '')}>
				<div className="wi-row">
					<h2 className="grow">{title}</h2>
					<button className="small" onClick={onClose} title={t('Schließen')}>
						✕
					</button>
				</div>
				<div className="wi-set-modal__body">{children}</div>
				{footer && <div className="wi-row wi-set-modal__foot">{footer}</div>}
			</div>
		</div>
	);
}

export function Loading({ data }: { data: unknown }) {
	if (data === null) return <p className="dim">{t('Nicht verfügbar')}</p>;
	return <div className="wi-spin static" />;
}
