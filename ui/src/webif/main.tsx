/* The web interface: http://<box>:8090/webif/ in a PC or phone browser.
 * A page of its own (bundle webif/webif.js, ui/build.mjs) on the same API
 * as the interface on the TV, plus module webif (key, screenshot,
 * message). ?box=http://ip:8090 points it at another box (development). */
import { createRoot } from 'react-dom/client';
import { createClient } from '../api/client';
import { Webif } from './Webif';
import '../styles/tokens.css';
import './webif.css';

const params = new URLSearchParams(location.search);
const box = params.get('box');
createRoot(document.getElementById('root')!).render(<Webif api={createClient(box ?? '', params.get('token') ?? '')} base={box ?? ''} />);
