/* Spatial focus navigation over the DOM.
 *
 * Markup contract:
 *   data-nav-layer="<priority>"  a layer (page, overlay, dialog). Only the
 *                                topmost layer (highest priority, then last in
 *                                document order) takes focus.
 *   data-nav                     a focusable element (also gets tabIndex -1)
 *   data-nav-id="<id>"           stable id, used by group memory
 *   data-nav-group="<id>"        a group (row, list, menu). Arrows look inside
 *                                the current group first; entering a group
 *                                restores the element it was left on.
 *   data-nav-autofocus           focus this when the layer takes focus
 *   data-nav-scroll              scroll container kept around the focus
 *   data-nav-disabled            skipped
 */

export type Dir = 'up' | 'down' | 'left' | 'right';

const groupMemory = new Map<string, string>();

/* layers where the user has moved the focus: until then an element marked
   data-nav-autofocus that appears late (after loading) still takes it */
const touched = new WeakSet<HTMLElement>();

export function activeLayer(): HTMLElement | null {
	const layers = Array.from(document.querySelectorAll<HTMLElement>('[data-nav-layer]'));
	let best: HTMLElement | null = null;
	let bestPrio = -Infinity;
	for (const l of layers) {
		const p = Number(l.dataset.navLayer || 0);
		if (p >= bestPrio) {
			best = l;
			bestPrio = p;
		}
	}
	return best;
}

function layerOf(el: Element): HTMLElement | null {
	return el.closest<HTMLElement>('[data-nav-layer]');
}

export function focusables(root: HTMLElement): HTMLElement[] {
	return Array.from(root.querySelectorAll<HTMLElement>('[data-nav]')).filter(
		(el) => layerOf(el) === root && !el.hasAttribute('data-nav-disabled') && visible(el),
	);
}

function visible(el: HTMLElement): boolean {
	const r = el.getBoundingClientRect();
	return r.width > 0 && r.height > 0;
}

function groupOf(el: Element): HTMLElement | null {
	return el.parentElement ? el.parentElement.closest<HTMLElement>('[data-nav-group]') : null;
}

function remember(el: HTMLElement) {
	let g = groupOf(el);
	while (g) {
		const id = el.dataset.navId;
		if (id) groupMemory.set(g.dataset.navGroup!, id);
		g = groupOf(g);
	}
}

export function forgetGroup(id: string) {
	groupMemory.delete(id);
}

export function rememberIn(groupId: string, navId: string) {
	groupMemory.set(groupId, navId);
}

export function focusEl(el: HTMLElement | null | undefined): boolean {
	if (!el) return false;
	if (el.tabIndex !== -1 && !el.hasAttribute('tabindex')) el.tabIndex = -1;
	el.focus({ preventScroll: true });
	remember(el);
	keepVisible(el);
	return true;
}

/** focus back on an element of a lower layer (the row a dialog was opened
 *  from), counted as the user's choice so ensureFocus keeps it */
export function restoreFocus(el: HTMLElement | null): boolean {
	if (!el || !el.isConnected || !el.hasAttribute('data-nav')) return false;
	const layer = layerOf(el);
	if (layer) touched.add(layer);
	return focusEl(el);
}

/** whether the focus in el's layer was moved by the user (keys, focusById),
 *  not only set by ensureFocus while the layer was filling */
export function focusedByUser(el: Element | null): boolean {
	const layer = el && layerOf(el);
	return !!layer && touched.has(layer);
}

export function focusById(id: string): boolean {
	const layer = activeLayer();
	if (!layer) return false;
	touched.add(layer);
	const el = layer.querySelector<HTMLElement>(`[data-nav-id="${cssEscape(id)}"]`);
	return el ? focusEl(el) : false;
}

function cssEscape(s: string): string {
	return s.replace(/["\\]/g, '\\$&');
}

/* keep the focused element inside every scroll container around it */
export function keepVisible(el: HTMLElement) {
	let box = el.parentElement ? el.parentElement.closest<HTMLElement>('[data-nav-scroll]') : null;
	while (box) {
		const b = box.getBoundingClientRect();
		const r = el.getBoundingClientRect();
		const marginY = Math.min(b.height * 0.18, r.height * 1.2);
		const marginX = Math.min(b.width * 0.12, r.width * 0.6);
		if (r.top < b.top + marginY) box.scrollTop -= b.top + marginY - r.top;
		else if (r.bottom > b.bottom - marginY) box.scrollTop += r.bottom - (b.bottom - marginY);
		if (r.left < b.left + marginX) box.scrollLeft -= b.left + marginX - r.left;
		else if (r.right > b.right - marginX) box.scrollLeft += r.right - (b.right - marginX);
		box = box.parentElement ? box.parentElement.closest<HTMLElement>('[data-nav-scroll]') : null;
	}
}

/* the element a layer starts on: autofocus, else group memory, else first */
export function initialFocus(layer: HTMLElement): HTMLElement | null {
	const items = focusables(layer);
	if (!items.length) return null;
	const auto = items.find((el) => el.hasAttribute('data-nav-autofocus'));
	return auto || items[0];
}

export function ensureFocus(): void {
	const layer = activeLayer();
	if (!layer) return;
	const cur = document.activeElement as HTMLElement | null;
	const valid = !!cur && cur !== document.body && layerOf(cur) === layer && cur.hasAttribute('data-nav') && visible(cur);
	if (valid && (touched.has(layer) || cur!.hasAttribute('data-nav-autofocus'))) return;
	const want = initialFocus(layer);
	if (!valid || (want && want !== cur && want.hasAttribute('data-nav-autofocus'))) focusEl(want);
}

interface Box {
	el: HTMLElement;
	r: DOMRect;
}

function score(from: DOMRect, to: DOMRect, dir: Dir): number {
	const fcx = from.left + from.width / 2;
	const fcy = from.top + from.height / 2;
	const tcx = to.left + to.width / 2;
	const tcy = to.top + to.height / 2;
	const eps = 1;
	let primary: number;
	let secondary: number;
	switch (dir) {
		case 'up':
			if (to.bottom > from.top + eps && tcy >= fcy) return Infinity;
			primary = Math.max(0, from.top - to.bottom);
			secondary = overlapGap(from.left, from.right, to.left, to.right, fcx, tcx);
			break;
		case 'down':
			if (to.top < from.bottom - eps && tcy <= fcy) return Infinity;
			primary = Math.max(0, to.top - from.bottom);
			secondary = overlapGap(from.left, from.right, to.left, to.right, fcx, tcx);
			break;
		case 'left':
			if (to.right > from.left + eps && tcx >= fcx) return Infinity;
			primary = Math.max(0, from.left - to.right);
			secondary = overlapGap(from.top, from.bottom, to.top, to.bottom, fcy, tcy);
			break;
		default:
			if (to.left < from.right - eps && tcx <= fcx) return Infinity;
			primary = Math.max(0, to.left - from.right);
			secondary = overlapGap(from.top, from.bottom, to.top, to.bottom, fcy, tcy);
	}
	return primary + secondary * 2.5;
}

/* 0 when the ranges overlap (aligned), else the distance between centres */
function overlapGap(a0: number, a1: number, b0: number, b1: number, ac: number, bc: number): number {
	if (b0 < a1 && b1 > a0) return Math.abs(ac - bc) * 0.1;
	return Math.abs(ac - bc);
}

function best(from: DOMRect, items: Box[], dir: Dir): Box | null {
	let found: Box | null = null;
	let s = Infinity;
	for (const b of items) {
		const v = score(from, b.r, dir);
		if (v < s) {
			s = v;
			found = b;
		}
	}
	return found;
}

/* moves focus; false when nothing lies in that direction */
export function move(dir: Dir): boolean {
	const layer = activeLayer();
	if (!layer) return false;
	touched.add(layer);
	const cur = document.activeElement as HTMLElement | null;
	if (!cur || layerOf(cur) !== layer || !cur.hasAttribute('data-nav')) {
		return focusEl(initialFocus(layer));
	}
	const from = cur.getBoundingClientRect();
	const all = focusables(layer)
		.filter((el) => el !== cur)
		.map((el) => ({ el, r: el.getBoundingClientRect() }));

	// inside the current group first, then anywhere on the layer
	const group = groupOf(cur);
	if (group) {
		const inGroup = all.filter((b) => groupOf(b.el) === group);
		const hit = best(from, inGroup, dir);
		if (hit) return focusEl(hit.el);
	}
	const hit = best(from, all, dir);
	if (!hit) return false;

	// entering another group: go back to where that group was left
	const target = groupOf(hit.el);
	if (target && target !== group) {
		const id = groupMemory.get(target.dataset.navGroup!);
		if (id) {
			const mem = target.querySelector<HTMLElement>(`[data-nav-id="${cssEscape(id)}"]`);
			if (mem && layerOf(mem) === layer && visible(mem)) return focusEl(mem);
		}
	}
	return focusEl(hit.el);
}
