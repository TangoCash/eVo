/* The bar over a recording, file or stream (player module): title, where it
 * stands and how long it is. It asks the box for the position each second
 * while it shows; LiveTV shows it after each key and keeps it while paused.
 */
import { useEffect, useState } from 'react';
import { Film, HardDrive, HdmiPort, History, Pause, Play, Tv } from 'lucide-react';
import type { PlaybackInfo } from '../api/types';
import { useApp } from '../lib/store';
import { Progress } from '../components/display';
import { t } from '../lib/i18n';
import './PlaybackBar.css';

export function clock(sec: number): string {
	const s = Math.max(0, Math.floor(sec));
	const h = Math.floor(s / 3600);
	const m = Math.floor((s % 3600) / 60);
	const r = String(s % 60).padStart(2, '0');
	return h ? `${h}:${String(m).padStart(2, '0')}:${r}` : `${m}:${r}`;
}

export function PlaybackBar({ initial, note }: { initial: PlaybackInfo; note?: string }) {
	const { api } = useApp();
	const [pb, setPb] = useState(initial);

	useEffect(() => setPb((p) => ({ ...p, ...initial })), [initial]);
	useEffect(() => {
		let gone = false;
		const tick = () =>
			api.playback().then(
				(p) => !gone && p.active && setPb(p),
				() => undefined,
			);
		tick();
		const timer = window.setInterval(tick, 1000);
		return () => {
			gone = true;
			window.clearInterval(timer);
		};
	}, [api]);

	const pos = pb.position ?? 0;
	const dur = pb.duration ?? 0;
	const Icon = pb.kind === 'recording' ? HardDrive : pb.kind === 'iptv' ? Tv : pb.kind === 'timeshift' ? History : pb.kind === 'hdmi' ? HdmiPort : Film;
	// timeshift: the buffer so far, how far behind live TV
	const ts = pb.kind === 'timeshift';
	return (
		<div className="pbar">
			<div className="pbar__panel">
				<div className="pbar__head">
					<Icon className="pbar__kind" />
					<span className="pbar__title">{ts ? t('Timeshift · {name}', { name: pb.title ?? '' }) : pb.title || t('Wiedergabe')}</span>
					{note && <span className="pbar__note">{note}</span>}
					{pb.paused ? <Pause className="pbar__state" /> : <Play className="pbar__state" />}
				</div>
				{dur > 0 ? (
					<div className="pbar__line">
						<span className="pbar__time num">{clock(pos)}</span>
						<Progress value={pos / dur} className="pbar__progress" />
						<span className="pbar__time num">{clock(dur)}</span>
						<span className={`pbar__left muted num ${ts ? 'pbar__left--wide' : ''}`}>{ts ? t('{t} hinter Live', { t: `−${clock(dur - pos)}` }) : `−${clock(dur - pos)}`}</span>
					</div>
				) : (
					pb.kind !== 'hdmi' && <div className="pbar__line muted">{t('Live-Stream')}</div>
				)}
				<div className="pbar__keys muted">{pb.kind === 'hdmi' ? t('TV halten / Zurück: Ende') : ts ? t('◀ ▶ 15 s / 30 s · ▲ ▼ 5 Min. · Play: Pause · Stop / Zurück: zu Live') : t('◀ ▶ 15 s / 30 s · ▲ ▼ 5 Min. · Play: Pause · Stop / Zurück: Ende')}</div>
			</div>
		</div>
	);
}
