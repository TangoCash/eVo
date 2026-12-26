/* Texts on the ready-made channel lists (module listupdate), for the TV's and
 * the web interface's settings. */
import type { ListUpdateStatus } from '../api/types';
import { t } from './i18n';

/** "2026-12-01" → "01.12.2026" */
export const listDate = (d?: string) => (d ? d.split('-').reverse().join('.') : '');

/** the row in Empfang */
export function listUpdateHint(s?: ListUpdateStatus | null): string {
	if (s?.positions.some((p) => p.update)) return t('Neue Listen verfügbar');
	const have = s?.positions.filter((p) => p.installed).map((p) => p.id) ?? [];
	return have.length ? t('Geladen: {list}', { list: have.join(', ') }) : t('Fertige Listen je Satellit laden, ohne Suchlauf');
}

/** a satellite's line */
export function listPositionHint(p: ListUpdateStatus['positions'][number]): string {
	if (!p.installed) return t('noch nicht geladen');
	const of = p.date ? t('geladen, Stand {date}', { date: listDate(p.date) }) : t('geladen');
	return p.update ? `${of} · ${t('neue Liste verfügbar')}` : of;
}

export function listUpdateResult(r: NonNullable<ListUpdateStatus['result']>): string {
	return [t('{n} Sender neu', { n: r.added }), t('{n} geändert', { n: r.updated }), r.removed ? t('{n} entfernt', { n: r.removed }) : '', t('{n} Listen neu', { n: r.listsAdded })].filter(Boolean).join(' · ');
}
