/* A long list operated with up/down: only the rows in view are in the DOM.
 * The list itself is the one focusable element; it moves its own index
 * (up/down by one, CH+/CH- by a page) and hands everything else on. */
import { useLayoutEffect, useRef, useState, type ReactNode } from 'react';
import type { ActionEvent } from '../nav/keys';
import { Nav } from './Nav';
import './VirtualList.css';

// the root font size, read once per window size: getComputedStyle on every
// render forces a style recalculation on each key
let remCache = 0;
function remPx(): number {
	if (!remCache) {
		remCache = parseFloat(getComputedStyle(document.documentElement).fontSize) || 16;
		window.addEventListener('resize', () => (remCache = 0), { once: true });
	}
	return remCache;
}

export function VirtualList<T>({
	id,
	items,
	index,
	onIndex,
	rowHeight,
	renderRow,
	onOk,
	onAction,
	autoFocus,
	className = '',
	onFocusChange,
	wrap,
}: {
	id: string;
	items: T[];
	index: number;
	onIndex: (i: number) => void;
	/** rem */
	rowHeight: number;
	renderRow: (item: T, i: number, selected: boolean, focused: boolean) => ReactNode;
	onOk?: (item: T, i: number) => void;
	onAction?: (e: ActionEvent, item: T | undefined, i: number) => boolean | void;
	autoFocus?: boolean;
	className?: string;
	onFocusChange?: (focused: boolean) => void;
	wrap?: boolean;
}) {
	const box = useRef<HTMLDivElement>(null);
	const [height, setHeight] = useState(0);
	const [focused, setFocused] = useState(false);
	const topRef = useRef(0);
	const rowPx = rowHeight * remPx();

	useLayoutEffect(() => {
		const el = box.current!;
		const measure = () => setHeight(el.clientHeight);
		measure();
		window.addEventListener('resize', measure);
		return () => window.removeEventListener('resize', measure);
	}, []);

	// keep the selected row inside the view, with a row of margin — worked
	// out while rendering, so a key costs one render, not two
	if (height) {
		const visible = Math.max(1, Math.floor(height / rowPx));
		const margin = visible > 4 ? 1 : 0;
		let firstRow = Math.round(topRef.current / rowPx);
		if (index < firstRow + margin) firstRow = index - margin;
		else if (index > firstRow + visible - 1 - margin) firstRow = index - visible + 1 + margin;
		firstRow = Math.max(0, Math.min(firstRow, items.length - visible));
		topRef.current = Math.max(0, firstRow) * rowPx;
	}
	const top = topRef.current;

	const visibleRows = Math.ceil(height / rowPx) + 2;
	const first = Math.max(0, Math.floor(top / rowPx) - 1);
	const last = Math.min(items.length, first + visibleRows + 1);
	const page = Math.max(1, Math.floor(height / rowPx) - 1);

	const step = (d: number): boolean => {
		if (!items.length) return false;
		let n = index + d;
		if (n < 0 || n >= items.length) {
			if (wrap && Math.abs(d) === 1) n = (n + items.length) % items.length;
			else if (Math.abs(d) > 1) n = Math.max(0, Math.min(items.length - 1, n));
			else return false;
		}
		if (n !== index) onIndex(n);
		return true;
	};

	return (
		<Nav
			id={id}
			className={`vlist ${focused ? 'vlist--focused' : ''} ${className}`}
			autoFocus={autoFocus}
			role="listbox"
			onFocus={() => {
				setFocused(true);
				onFocusChange?.(true);
			}}
			onBlur={() => {
				setFocused(false);
				onFocusChange?.(false);
			}}
			onAction={(e) => {
				if (onAction && onAction(e, items[index], index) === true) return true;
				switch (e.action) {
					case 'up':
						return step(-1);
					case 'down':
						return step(1);
					case 'chUp':
						return step(-page);
					case 'chDown':
						return step(page);
					case 'ok':
						if (items[index] !== undefined && onOk) {
							onOk(items[index], index);
							return true;
						}
				}
			}}
		>
			<div className="vlist__view" ref={box}>
				<div className="vlist__inner" style={{ height: items.length * rowPx, transform: `translateY(${-top}px)` }}>
					{items.slice(first, last).map((it, k) => {
						const i = first + k;
						return (
							<div
								key={i}
								className={`vlist__row ${i === index ? 'vlist__row--selected' : ''}`}
								style={{ transform: `translateY(${i * rowPx}px)`, height: rowPx }}
								onMouseEnter={() => onIndex(i)}
								onClick={() => onOk?.(it, i)}
							>
								{renderRow(it, i, i === index, focused && i === index)}
							</div>
						);
					})}
				</div>
			</div>
		</Nav>
	);
}
