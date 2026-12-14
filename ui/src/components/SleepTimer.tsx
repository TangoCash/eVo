/* The sleep timer (SLEEP key): standby at the end of the programme on air
 * (first, so OK takes it; in its last minute the next one's), after a time, or off (system module). */
import { useMemo } from 'react';
import { hhmm } from '../lib/format';
import { t } from '../lib/i18n';
import { useApp } from '../lib/store';
import { Picker } from './controls';

const MINUTES = [15, 30, 45, 60, 90, 120];

export function SleepTimer({ onClose }: { onClose: () => void }) {
	const app = useApp();
	const now = Math.floor(Date.now() / 1000);
	// the programme on air; in its last minute the next one
	const nn = app.current?.state === 'live' ? app.nowNext : null;
	const ev = nn?.now && nn.now.start + nn.now.duration > now + 60 ? nn.now : nn?.next;
	const end = ev ? ev.start + ev.duration : 0;
	const options = useMemo(() => {
		const o: { value: string; label: string }[] = [];
		if (ev) o.push({ value: 'end', label: t('Ende von {title} ({time})', { title: ev.title, time: hhmm(end) }) });
		for (const m of MINUTES) o.push({ value: String(m), label: t('In {n} Minuten ({time})', { n: m, time: hhmm(now + m * 60) }) });
		if (app.sleepAt) o.push({ value: 'off', label: t('Aus') });
		return o;
		// eslint-disable-next-line react-hooks/exhaustive-deps -- once, when it opens
	}, []);
	const pick = (v: string) => {
		onClose();
		const req = v === 'off' ? { off: true } : v === 'end' ? { at: end } : { minutes: Number(v) };
		app.api.setSleep(req).then(
			(s) => app.toast(s.at ? t('Sleeptimer: Standby um {time}', { time: hhmm(s.at) }) : t('Sleeptimer aus'), 'ok'),
			(e) => app.toast(e.message, 'error'),
		);
	};
	return (
		<Picker<string>
			title={app.sleepAt ? t('Sleeptimer · Standby um {time}', { time: hhmm(app.sleepAt) }) : t('Sleeptimer')}
			options={options}
			onPick={pick}
			onClose={onClose}
		/>
	);
}
