/* The resolution choices of Bild & Ton (TV and web interface): the modes
 * evod offers (GET /api/settings/system "resolutions"), those the TV does
 * not report over HDMI marked, as they may leave a black screen (a change
 * is undone after 30 s without a yes). */
import type { SystemSettings } from '../api/types';
import { t } from './i18n';

/** driver name -> "1080p 50 Hz"; no Hz in the name means 60 */
export function modeLabel(mode: string): string {
	const m = /^(\d+)([ip])(\d*)$/.exec(mode);
	if (!m) return mode;
	return `${m[1]}${m[2]} ${m[3] || '60'} Hz${m[1] === '2160' ? ' (UHD)' : ''}`;
}

const OLD = ['720p50', '1080i50', '1080p50', '2160p50'];

export function resolutionOptions(s: SystemSettings): { value: string; label: string }[] {
	const list = s.resolutions ?? OLD.map((mode) => ({ mode, tv: true }));
	const opts = [{ value: 'auto', label: t('Automatisch') }];
	for (const r of list) opts.push({ value: r.mode, label: r.tv ? modeLabel(r.mode) : `${modeLabel(r.mode)} · ${t('vom Fernseher nicht gemeldet')}` });
	// a setting the driver no longer has stays visible
	if (s.resolution !== 'auto' && !list.some((r) => r.mode === s.resolution)) opts.push({ value: s.resolution, label: modeLabel(s.resolution) });
	return opts;
}
