/* The QR code of the web interface's phone remote (http://<box>/webif/
 * ?remote=<phone key>; core/http.cpp): Settings → System and TEXT in the
 * menu open it. */
import { useEffect, useState } from 'react';
import { useApp } from '../lib/store';
import { useAsync } from '../lib/hooks';
import { t } from '../lib/i18n';
import { qrMatrix } from '../lib/qr';
import { Button } from './controls';
import { Spinner } from './display';
import { Dialog } from './Dialog';
import './PhoneQr.css';

/** the QR code of the web interface's remote with the phone key: a phone
 *  that opens it presses the remote's keys without the login */
export function PhoneQr({ onClose }: { onClose: () => void }) {
	const app = useApp();
	const net = useAsync(() => app.api.network(), [app.api]);
	const [key, setKey] = useState<string | null>(null);
	const [renewing, setRenewing] = useState(false);
	useEffect(() => {
		app.api
			.phoneRemote()
			.then((r) => setKey(r.key))
			.catch((e: any) => app.toast(e.message, 'error'));
	}, [app.api]);
	const renew = async () => {
		setRenewing(true);
		try {
			setKey((await app.api.phoneRemote(true)).key);
			app.toast(t('Neuer Code: Handys mit dem alten müssen ihn neu scannen'), 'ok');
		} catch (e: any) {
			app.toast(e.message, 'error');
		}
		setRenewing(false);
	};
	const addr = net.data?.address;
	const url = addr && key ? `http://${addr}/webif/?remote=${key}` : null;
	const m = url ? qrMatrix(url) : null;
	return (
		<Dialog
			title={t('Handy als Fernbedienung')}
			help="settings/system/phone"
			onClose={onClose}
			footer={
				<>
					<Button id="phone-renew" variant="ghost" disabled={renewing || !key} onOk={renew}>
						{t('Neuer Code')}
					</Button>
					<Button id="phone-close" variant="primary" onOk={onClose} autoFocus>
						{t('Schließen')}
					</Button>
				</>
			}
		>
			<div className="phone-qr">
				{m ? (
					<svg className="phone-qr__code" viewBox={`-4 -4 ${m.length + 8} ${m.length + 8}`} shapeRendering="crispEdges" aria-label={url ?? ''}>
						<rect x={-4} y={-4} width={m.length + 8} height={m.length + 8} fill="#fff" />
						<path d={m.flatMap((row, y) => row.map((d, x) => (d ? `M${x} ${y}h1v1h-1z` : ''))).join('')} fill="#000" />
					</svg>
				) : (
					<Spinner />
				)}
				<p className="sgroup__note">{t('Mit der Kamera des Handys scannen: die Fernbedienung der Weboberfläche öffnet sich, ohne Anmeldung. Das Handy muss im selben Netz sein. Der Code erlaubt nur die Tasten der Fernbedienung.')}</p>
				{url && <p className="phone-qr__url">{`http://${addr}/webif/`}</p>}
			</div>
		</Dialog>
	);
}
