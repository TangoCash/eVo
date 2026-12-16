/* A spectrum while sound alone plays (player module, event "spectrum"):
 * 32 bands, low to high, for the moment heard. Only for what libeplayer3
 * decodes itself (FLAC, Vorbis, Opus, WAV ...); MP3, AAC and AC3 go to the
 * box's decoder unseen and show none. Shown while the events come, gone
 * half a second after the last. */
import { useEffect, useRef, useState } from 'react';
import { useApp } from '../lib/store';
import './Spectrum.css';

const BANDS = 32;

export function Spectrum({ title }: { title?: string }) {
	const app = useApp();
	const [on, setOn] = useState(false);
	const bars = useRef<(HTMLDivElement | null)[]>([]);
	const last = useRef(0);

	useEffect(() => {
		const off = app.api.subscribe((e) => {
			if (e.type !== 'spectrum') return;
			last.current = Date.now();
			setOn(true);
			// straight to the bars: no render per frame
			e.bands.forEach((v, i) => {
				const b = bars.current[i];
				if (b) b.style.transform = `scaleY(${Math.max(0.02, v / 100)})`;
			});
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
			{title && <div className="spectrum__title">{title}</div>}
			<div className="spectrum__bars">
				{Array.from({ length: BANDS }, (_, i) => (
					<div key={i} className="spectrum__bar" ref={(el) => (bars.current[i] = el)} />
				))}
			</div>
		</div>
	);
}
