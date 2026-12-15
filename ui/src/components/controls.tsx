/* Buttons, toggles, selects, text fields, sliders — all remote-operable. */
import { useState, type ReactNode } from 'react';
import { Check, ChevronLeft, ChevronRight } from 'lucide-react';
import type { LucideIcon } from 'lucide-react';
import { Nav } from './Nav';
import type { ActionEvent } from '../nav/keys';
import { Keyboard } from './Keyboard';
import { Dialog } from './Dialog';
import './controls.css';

export function Button({
	id,
	icon: Icon,
	children,
	variant = 'secondary',
	onOk,
	autoFocus,
	disabled,
	className = '',
}: {
	id?: string;
	icon?: LucideIcon;
	children?: ReactNode;
	variant?: 'primary' | 'secondary' | 'ghost' | 'danger';
	onOk?: () => void;
	autoFocus?: boolean;
	disabled?: boolean;
	className?: string;
}) {
	return (
		<Nav id={id} className={`btn btn--${variant} ${children ? '' : 'btn--icon'} ${className}`} onOk={onOk} autoFocus={autoFocus} disabled={disabled}>
			{Icon && <Icon className="btn__icon" strokeWidth={2} />}
			{children && <span>{children}</span>}
		</Nav>
	);
}

/* a settings row: label, value, and what OK / left / right do */
export function Row({
	id,
	label,
	hint,
	icon: Icon,
	value,
	onOk,
	onLeft,
	onRight,
	autoFocus,
	disabled,
	chevron,
	onAction,
	className,
}: {
	id: string;
	label: ReactNode;
	hint?: ReactNode;
	icon?: LucideIcon;
	value?: ReactNode;
	onOk?: () => void;
	onLeft?: () => void;
	onRight?: () => void;
	autoFocus?: boolean;
	disabled?: boolean;
	chevron?: boolean;
	/** other keys, before left/right */
	onAction?: (e: ActionEvent) => boolean | void;
	className?: string;
}) {
	return (
		<Nav
			id={id}
			className={'row' + (className ? ' ' + className : '')}
			onOk={onOk}
			autoFocus={autoFocus}
			disabled={disabled}
			onAction={(e) => {
				if (onAction?.(e) === true) return true;
				if (e.action === 'left' && onLeft) return onLeft(), true;
				if (e.action === 'right' && onRight) return onRight(), true;
			}}
		>
			{Icon && (
				<span className="row__icon">
					<Icon strokeWidth={1.8} />
				</span>
			)}
			<span className="row__text">
				<span className="row__label">{label}</span>
				{hint && <span className="row__hint">{hint}</span>}
			</span>
			{value !== undefined && <span className="row__value">{value}</span>}
			{chevron && <ChevronRight className="row__chevron" />}
		</Nav>
	);
}

export function Toggle({ id, label, hint, icon, value, onChange, autoFocus, disabled }: { id: string; label: ReactNode; hint?: ReactNode; icon?: LucideIcon; value: boolean; onChange: (v: boolean) => void; autoFocus?: boolean; disabled?: boolean }) {
	return (
		<Row
			id={id}
			label={label}
			hint={hint}
			icon={icon}
			autoFocus={autoFocus}
			disabled={disabled}
			onOk={() => onChange(!value)}
			onLeft={() => value && onChange(false)}
			onRight={() => !value && onChange(true)}
			value={
				<span className={`switch ${value ? 'switch--on' : ''}`}>
					<span className="switch__knob" />
				</span>
			}
		/>
	);
}

export interface Option<T> {
	value: T;
	label: string;
}

/* left/right steps through the options, OK opens the full list */
export function Select<T extends string | number>({ id, label, hint, icon, value, options, onChange, autoFocus, disabled }: { id: string; label: ReactNode; hint?: ReactNode; icon?: LucideIcon; value: T; options: Option<T>[]; onChange: (v: T) => void; autoFocus?: boolean; disabled?: boolean }) {
	const [open, setOpen] = useState(false);
	const i = Math.max(0, options.findIndex((o) => o.value === value));
	const step = (d: number) => {
		const n = options[i + d];
		if (n) onChange(n.value);
	};
	return (
		<>
			<Row
				id={id}
				label={label}
				hint={hint}
				icon={icon}
				autoFocus={autoFocus}
				disabled={disabled}
				onOk={() => setOpen(true)}
				onLeft={() => step(-1)}
				onRight={() => step(1)}
				value={
					<span className="select">
						<ChevronLeft className={`select__arrow ${i > 0 ? '' : 'select__arrow--off'}`} />
						<span className="select__value">{options[i]?.label}</span>
						<ChevronRight className={`select__arrow ${i < options.length - 1 ? '' : 'select__arrow--off'}`} />
					</span>
				}
			/>
			{open && (
				<Picker
					title={label}
					options={options}
					value={value}
					onPick={(v) => {
						setOpen(false);
						onChange(v);
					}}
					onClose={() => setOpen(false)}
				/>
			)}
		</>
	);
}

export function Picker<T extends string | number>({ title, options, value, onPick, onClose }: { title: ReactNode; options: Option<T>[]; value?: T; onPick: (v: T) => void; onClose: () => void }) {
	return (
		<Dialog title={title} onClose={onClose} narrow help="picker">
			<div className="picker" data-nav-group="picker" data-nav-scroll="">
				{options.map((o) => (
					<Nav key={String(o.value)} id={`opt-${o.value}`} className={`picker__item ${o.value === value ? 'picker__item--on' : ''}`} autoFocus={o.value === value} onOk={() => onPick(o.value)}>
						<span>{o.label}</span>
						{o.value === value && <Check className="picker__check" />}
					</Nav>
				))}
			</div>
		</Dialog>
	);
}

/* a text value; OK opens the on-screen keyboard */
export function TextField({ id, label, hint, icon, value, onChange, placeholder, kind = 'text', autoFocus, disabled, onAction }: { id: string; label: ReactNode; hint?: ReactNode; icon?: LucideIcon; value: string; onChange: (v: string) => void; placeholder?: string; kind?: 'text' | 'url' | 'ip' | 'number'; autoFocus?: boolean; disabled?: boolean; onAction?: (e: ActionEvent) => boolean | void }) {
	const [editing, setEditing] = useState(false);
	return (
		<>
			<Row id={id} label={label} hint={hint} icon={icon} autoFocus={autoFocus} disabled={disabled} onAction={onAction} onOk={() => setEditing(true)} value={<span className={`field ${value ? '' : 'field--empty'}`}>{value || placeholder || '—'}</span>} />
			{editing && (
				<Keyboard
					title={label}
					value={value}
					kind={kind}
					onDone={(v) => {
						setEditing(false);
						onChange(v);
					}}
					onCancel={() => setEditing(false)}
				/>
			)}
		</>
	);
}

export function Slider({ id, label, icon, value, min, max, step = 1, unit = '', onChange }: { id: string; label: ReactNode; icon?: LucideIcon; value: number; min: number; max: number; step?: number; unit?: string; onChange: (v: number) => void }) {
	const p = (value - min) / (max - min);
	return (
		<Row
			id={id}
			label={label}
			icon={icon}
			onLeft={() => onChange(Math.max(min, value - step))}
			onRight={() => onChange(Math.min(max, value + step))}
			value={
				<span className="slider">
					<span className="slider__track">
						<span className="slider__fill" style={{ transform: `scaleX(${p})` }} />
					</span>
					<span className="slider__value num">
						{value}
						{unit}
					</span>
				</span>
			}
		/>
	);
}
