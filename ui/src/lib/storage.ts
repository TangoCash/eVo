/* The storage setting (module storage), for the TV and the web interface. */
import type { StorageSettings } from '../api/types';
import { bytes } from './format';
import { t } from './i18n';

export const OTHER_DIR = '…';

/** the box's flash, the media there now, the directory set, another one */
export function storageOptions(s: StorageSettings) {
	const l = s.options.map((o) => ({ value: o.path, label: `${o.name} (${o.path})` }));
	if (s.dir && !l.some((o) => o.value === s.dir)) l.push({ value: s.dir, label: s.dir });
	return [{ value: '', label: t('interner Speicher') }, ...l, { value: OTHER_DIR, label: t('anderer Pfad …') }];
}

/** what is there: "TV-Programm 31 MB · Senderlogos 3 MB" */
export function storageHint(s: StorageSettings) {
	const parts = s.parts.map((p) => `${t(p.title)} ${bytes(p.size)}`).join(' · ');
	return s.available ? parts : `${t('Datenträger fehlt, solange interner Speicher')} · ${parts}`;
}
