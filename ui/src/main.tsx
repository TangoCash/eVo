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
 *   ?box=http://ip:8090 evod on another machine (desktop development)
 *   otherwise          evod that served this page (the box itself)
 * The esbuild dev server (port 8091) has no evod behind it, so it
 * defaults to the mock. */
const params = new URLSearchParams(location.search);
const box = params.get('box');
const devServer = location.port === '8091';
const useMock = params.get('mock') === '1' || (devServer && !box);
const api = useMock ? createMock() : createClient(box ?? '');

/* evo-desktop: a desktop browser (full effects, mouse). evo-box: the box's
   browser (evo-browser, Qt WebEngine or WPE WebKit; the local tests pose as
   QtWebEngine), on a Cortex-A15 — the lighter effects of styles/base.css
   ("box profile"); ?full turns it off to compare */
if (!/QtWebEngine|evo-browser\//.test(navigator.userAgent)) document.body.classList.add('evo-desktop');
else if (!params.has('full')) document.body.classList.add('evo-box');

createRoot(document.getElementById('root')!).render(<App api={api} />);
