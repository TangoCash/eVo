import { createRoot } from 'react-dom/client';
import { createClient } from './api/client';
import { createMock } from './api/mock';
import { App } from './App';
import './styles/tokens.css';
import './styles/themes.css';
import './styles/base.css';
import { applyStoredTheme } from './lib/theme';

applyStoredTheme();

// ?lite: debug switch, see styles/base.css
if (new URLSearchParams(location.search).has('lite')) document.documentElement.classList.add('lite');

/* Which backend:
 *   ?mock=1            MOCK DATA (api/mock.ts), no box needed
 *   ?box=http://ip:8090 evod on another machine (desktop development),
 *                      with &token= its API token (api.secret.json)
 *   otherwise          evod that served this page (the box itself)
 * The esbuild dev server (port 8091) has no evod behind it, so it
 * defaults to the mock. */
const params = new URLSearchParams(location.search);
const box = params.get('box');
const devServer = location.port === '8091';
const useMock = params.get('mock') === '1' || (devServer && !box);
const api = useMock ? createMock() : createClient(box ?? '', params.get('token') ?? '');

/* evo-desktop: a desktop browser (full effects, mouse). evo-box: the box's
   browser (evo-browser on WPE WebKit, "evo-browser/" in its user agent), on
   a Cortex-A15 — the lighter effects of styles/base.css ("box profile");
   ?full turns it off to compare */
if (!/evo-browser\//.test(navigator.userAgent)) document.body.classList.add('evo-desktop');
else if (!params.has('full')) document.body.classList.add('evo-box');

createRoot(document.getElementById('root')!).render(<App api={api} />);
