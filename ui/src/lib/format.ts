import { getLang, locale, t as tr } from './i18n';

const pad = (n: number) => (n < 10 ? '0' : '') + n;

export function hhmm(t: number): string {
	const d = new Date(t * 1000);
	return `${pad(d.getHours())}:${pad(d.getMinutes())}`;
}

const WEEKDAYS = ['Sonntag', 'Montag', 'Dienstag', 'Mittwoch', 'Donnerstag', 'Freitag', 'Samstag'];
const WD_SHORT = ['So', 'Mo', 'Di', 'Mi', 'Do', 'Fr', 'Sa'];
const MONTHS = ['Januar', 'Februar', 'März', 'April', 'Mai', 'Juni', 'Juli', 'August', 'September', 'Oktober', 'November', 'Dezember'];

/* short weekday in the interface's language (not German) */
const wdShort = (d: Date) => d.toLocaleDateString(locale(), { weekday: 'short' });

export function longDate(d: Date): string {
	if (getLang() !== 'de') return d.toLocaleDateString(locale(), { weekday: 'long', day: 'numeric', month: 'long' });
	return `${WEEKDAYS[d.getDay()]}, ${d.getDate()}. ${MONTHS[d.getMonth()]}`;
}

export function dayLabel(t: number, ref = Date.now()): string {
	const d = new Date(t * 1000);
	const a = new Date(ref);
	a.setHours(0, 0, 0, 0);
	const b = new Date(d);
	b.setHours(0, 0, 0, 0);
	const diff = Math.round((b.getTime() - a.getTime()) / 86400000);
	if (diff === 0) return tr('Heute');
	if (diff === 1) return tr('Morgen');
	if (diff === -1) return tr('Gestern');
	if (getLang() !== 'de') return `${wdShort(d)} ${d.getDate()}/${d.getMonth() + 1}`;
	return `${WD_SHORT[d.getDay()]}, ${d.getDate()}.${d.getMonth() + 1}.`;
}

export function shortDate(t: number): string {
	const d = new Date(t * 1000);
	if (getLang() !== 'de') return `${wdShort(d)} ${pad(d.getDate())}/${pad(d.getMonth() + 1)}`;
	return `${WD_SHORT[d.getDay()]} ${pad(d.getDate())}.${pad(d.getMonth() + 1)}.`;
}

export function minutes(sec: number): string {
	const m = Math.round(sec / 60);
	if (m < 60) return tr('{m} Min.', { m });
	const h = Math.floor(m / 60);
	const r = m % 60;
	return r ? tr('{h} Std. {m} Min.', { h, m: r }) : tr('{h} Std.', { h });
}

export function bytes(n: number): string {
	if (n >= 1e12) return `${(n / 1e12).toFixed(1)} TB`;
	if (n >= 1e9) return `${(n / 1e9).toFixed(1)} GB`;
	if (n >= 1e6) return `${Math.round(n / 1e6)} MB`;
	return `${Math.round(n / 1e3)} kB`;
}

export function progress(start: number, duration: number, t = Date.now() / 1000): number {
	if (duration <= 0) return 0;
	return Math.max(0, Math.min(1, (t - start) / duration));
}

export function remaining(start: number, duration: number, t = Date.now() / 1000): string {
	const left = Math.max(0, start + duration - t);
	return tr('noch {n} Min.', { n: Math.ceil(left / 60) });
}

export function position(p: number): string {
	if (p >= 0) return tr('{p}°O', { p: (p / 10).toFixed(1) });
	return `${(-p / 10).toFixed(1)}°W`;
}
