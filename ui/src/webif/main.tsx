/* The web interface: http://<box>:8090/webif/ in a PC or phone browser.
 * A page of its own (bundle webif/webif.js, ui/build.mjs) on the same API
 * as the interface on the TV, plus module webif (key, screenshot,
 * message). ?box=http://ip:8090 points it at another box (development).
 * #phone: the remote alone, for a phone (the TV's QR code leads there). */
import { createRoot } from 'react-dom/client';
import { createClient } from '../api/client';
import { useEffect, useState } from 'react';
import { PhoneRemote, Webif } from './Webif';
import '../styles/tokens.css';
import './webif.css';

const params = new URLSearchParams(location.search);
const box = params.get('box');
const api = createClient(box ?? '', params.get('token') ?? '');

/** #phone (the TV's QR code): the remote alone, else the whole interface */
function Page() {
	const [phone, setPhone] = useState(location.hash === '#phone');
	useEffect(() => {
		const onHash = () => setPhone(location.hash === '#phone');
		window.addEventListener('hashchange', onHash);
		return () => window.removeEventListener('hashchange', onHash);
	}, []);
	return phone ? <PhoneRemote api={api} base={box ?? ''} /> : <Webif api={api} base={box ?? ''} />;
}

createRoot(document.getElementById('root')!).render(<Page />);
