/* Texts on the boot slots (module multiboot), for the TV's and the web
 * interface's dialogs. */
import type { MultibootStatus } from '../api/types';
import { t } from './i18n';

type Slot = MultibootStatus['slots'][number];

export const imageName = (s: Slot) => (s.empty ? t('kein Image') : [s.name, s.version].filter(Boolean).join(' ') || t('unbekanntes Image'));

export const slotName = (s: Slot) => `Slot ${s.number} · ${imageName(s)}`;

/** when it was built */
export const slotHint = (s: Slot) => (s.date ? t('Stand {date}', { date: s.date.split('-').reverse().join('.') }) : undefined);

/** the boxmode to start with: the running one, unless another was chosen */
export const bootMode = (b: MultibootStatus, chosen: string | null) => chosen ?? b.mode ?? '1';

export const hasModes = (b: MultibootStatus) => b.slots.some((s) => s.modes.length > 0);

export const modeOptions = () => [
	{ value: '1', label: t('1 – ohne Bild im Bild') },
	{ value: '12', label: t('12 – mit Bild im Bild') },
];
