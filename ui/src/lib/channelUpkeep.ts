/* Texts on the channel upkeep (module channels, updateFromBroadcast), for the
 * TV's and the web interface's settings. */
import type { ChannelSettings } from '../api/types';
import { dayLabel, hhmm } from './format';
import { t } from './i18n';

export function upkeepHint(s: ChannelSettings): string {
	const l = s.last;
	if (!s.autoUpdate || !l) return t('Namen, neue und umgezogene Sender aus dem EPG-Durchlauf');
	const what = [l.added ? t('{n} Sender neu', { n: l.added }) : '', l.updated ? t('{n} geändert', { n: l.updated }) : '', l.moved ? t('{n} umgezogen', { n: l.moved }) : '', l.removed ? t('{n} entfernt', { n: l.removed }) : ''].filter(Boolean).join(' · ');
	return `${t('zuletzt {when}', { when: `${dayLabel(l.at)} ${hhmm(l.at)}` })}: ${what || t('nichts geändert')}`;
}

export function removeHint(s: ChannelSettings): string {
	const rule = t('erst nach einer Woche ohne Signal; Favoriten und eigene Listen bleiben');
	return s.gone ? `${t('{n} nicht mehr gefunden', { n: s.gone })} · ${rule}` : rule;
}
