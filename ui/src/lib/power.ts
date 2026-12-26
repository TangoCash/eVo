/* The power actions as the TV interface asks for them (Settings → System, the
 * home screen's restart menu). */

export type PowerAction = 'reboot' | 'restart-ui' | 'standby' | 'shutdown' | 'neutrino' | 'update';

export const POWER: Record<PowerAction, { title: string; text: string; confirm: string; done: string }> = {
	standby: { title: 'In Standby schalten?', text: 'Laufende Aufnahmen gehen weiter.', confirm: 'Standby', done: 'Standby' },
	'restart-ui': { title: 'Oberfläche neu starten?', text: 'evod und die Oberfläche starten neu, Aufnahmen laufen weiter.', confirm: 'Neu starten', done: 'Oberfläche startet neu' },
	reboot: { title: 'Receiver neu starten?', text: 'Laufende Aufnahmen werden beendet.', confirm: 'Neu starten', done: 'Receiver startet neu' },
	neutrino: { title: 'Zu Neutrino wechseln?', text: 'evo wird beendet, der Receiver startet ab jetzt Neutrino.', confirm: 'Wechseln', done: 'Neutrino startet' },
	shutdown: { title: 'Receiver ausschalten?', text: 'Laufende Aufnahmen werden beendet, Timer starten ihn nicht mehr.', confirm: 'Ausschalten', done: 'Receiver wird ausgeschaltet' },
	update: { title: 'Update installieren?', text: 'Der Receiver startet danach neu.', confirm: 'Installieren', done: 'Update wird installiert' },
};
