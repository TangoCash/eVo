/* A spectrum while sound alone plays (player module, event "spectrum"):
 * 32 bands, low to high, for the moment heard; files and streams without
 * video. Shown while the events come, gone half a second after the last.
 * Its backdrop is the page's own: the theme's gradient, a glow in the
 * accent colour that swells with the low bands, the bars mirrored on the
 * floor (the video plane stays black). */
import { useEffect, useRef, useState } from 'react';
import { useApp } from '../lib/store';
import './Spectrum.css';

const BANDS = 32;

export function Spectrum({ title }: { title?: string }) {
	const app = useApp();
	const [on, setOn] = useState(false);
	const bars = useRef<(HTMLDivElement | null)[]>([]);
	const mirror = useRef<(HTMLDivElement | null)[]>([]);
	const glow = useRef<HTMLDivElement | null>(null);
	const last = useRef(0);

	useEffect(() => {
		const off = app.api.subscribe((e) => {
			if (e.type !== 'spectrum') return;
			last.current = Date.now();
			setOn(true);
			// straight to the bars: no render per frame
			e.bands.forEach((v, i) => {
				const t = `scaleY(${Math.max(0.02, v / 100)})`;
				const b = bars.current[i];
				if (b) b.style.transform = t;
				const m = mirror.current[i];
				if (m) m.style.transform = t;
			});
			// the glow: the low third of the bands
			const low = e.bands.slice(0, Math.ceil(e.bands.length / 3));
			const lvl = low.length ? low.reduce((a, v) => a + v, 0) / low.length / 100 : 0;
			if (glow.current) {
				glow.current.style.opacity = String(0.25 + 0.6 * lvl);
				glow.current.style.transform = `translate(-50%, -50%) scale(${0.85 + 0.35 * lvl})`;
			}
		});
		const timer = window.setInterval(() => {
			if (Date.now() - last.current > 500) setOn(false);
		}, 250);
		return () => {
			off();
			window.clearInterval(timer);
		};
	}, [app.api]);

	if (!on) return null;
	return (
		<div className="spectrum">
			<div className="spectrum__glow" ref={glow} />
			{title && <div className="spectrum__title">{title}</div>}
			<div className="spectrum__stage">
				<div className="spectrum__bars">
					{Array.from({ length: BANDS }, (_, i) => (
						<div key={i} className="spectrum__bar" ref={(el) => (bars.current[i] = el)} />
					))}
				</div>
				<div className="spectrum__floor" aria-hidden>
					{Array.from({ length: BANDS }, (_, i) => (
						<div key={i} className="spectrum__bar" ref={(el) => (mirror.current[i] = el)} />
					))}
				</div>
			</div>
		</div>
	);
}
