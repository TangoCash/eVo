/* A text (an address) as a QR code with its quiet zone, black on white
 * whatever the theme; nothing when it is too long for lib/qr.ts. */
import { useMemo } from 'react';
import { qrMatrix } from '../lib/qr';
import './QrCode.css';

export function QrCode({ text }: { text: string }) {
	const m = useMemo(() => qrMatrix(text), [text]);
	if (!m) return null;
	return (
		<svg className="qr-code" viewBox={`-4 -4 ${m.length + 8} ${m.length + 8}`} shapeRendering="crispEdges" aria-label={text}>
			<rect x={-4} y={-4} width={m.length + 8} height={m.length + 8} fill="#fff" />
			<path d={m.flatMap((row, y) => row.map((d, x) => (d ? `M${x} ${y}h1v1h-1z` : ''))).join('')} fill="#000" />
		</svg>
	);
}
