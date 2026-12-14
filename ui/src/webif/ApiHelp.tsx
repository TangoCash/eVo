/* The web interface's API help: how to reach evod's API (port 8090 with a
 * token, port 80 for the web interface) and every route — the list from
 * evod itself (GET /api/routes), the descriptions from apidoc.ts. A route
 * without a description shows as undocumented. */
import { useEffect, useMemo, useState } from 'react';
import { t } from '../lib/i18n';
import { GROUPS, ROUTES, type RouteDoc } from './apidoc';

interface Route {
	method: string;
	path: string;
	module: string;
	/** what port 80 allows: null = 8090 only */
	webif: 'read' | 'login' | null;
	/** port 80 allows only these values of the placeholders */
	webifOnly?: string[];
}

// handled by core/http.cpp, not in the route table
const EXTRA: Route[] = [
	{ method: 'GET', path: '/api/events', module: 'core', webif: 'read' },
	{ method: 'GET', path: '/api/login', module: 'core', webif: 'read' },
	{ method: 'POST', path: '/api/login', module: 'core', webif: 'read' },
	{ method: 'PUT', path: '/api/login', module: 'core', webif: 'login' },
	{ method: 'POST', path: '/api/logout', module: 'core', webif: 'read' },
];

export function ApiHelp({ base }: { base: string }) {
	const [routes, setRoutes] = useState<Route[] | null>(null);
	const [err, setErr] = useState('');
	const [filter, setFilter] = useState('');

	useEffect(() => {
		fetch(base + '/api/routes')
			.then((r) => (r.ok ? r.json() : Promise.reject(new Error(r.statusText))))
			.then((r: Route[]) => setRoutes([...r, ...EXTRA]))
			.catch((e) => setErr(String(e?.message ?? e)));
	}, [base]);

	const groups = useMemo(() => {
		const f = filter.trim().toLowerCase();
		const map = new Map<string, { route: Route; doc?: RouteDoc }[]>();
		for (const route of routes ?? []) {
			const doc = ROUTES[`${route.method} ${route.path}`];
			if (f && !`${route.method} ${route.path} ${route.module} ${doc?.summary ?? ''}`.toLowerCase().includes(f)) continue;
			if (!map.has(route.module)) map.set(route.module, []);
			map.get(route.module)!.push({ route, doc });
		}
		for (const l of map.values()) l.sort((a, b) => a.route.path.localeCompare(b.route.path) || a.route.method.localeCompare(b.route.method));
		return [...map.entries()].sort(([a], [b]) => (a === 'core' ? -1 : b === 'core' ? 1 : a.localeCompare(b)));
	}, [routes, filter]);

	const host = location.hostname;
	return (
		<div className="wi-api">
			<section className="wi-card">
				<h2>{t('Zugang zur API')}</h2>
				<dl>
					<dt>
						<code>http://{host}:8090/api/…</code>
					</dt>
					<dd>
						{t('Die ganze API. Von der Box selbst frei, aus dem Netz nur mit einem API-Token (Box → Zugang):')}{' '}
						<code>Authorization: Bearer &lt;token&gt;</code>, <code>?token=&lt;token&gt;</code>{' '}
						{t('(Event-Streams, Bilder) oder im Browser einmal')} <code>http://{host}:8090/?token=&lt;token&gt;</code>{' '}
						{t('(setzt ein Cookie).')}
					</dd>
					<dt>
						<code>http://{host}/api/…</code>
					</dt>
					<dd>
						{t('Die Weboberfläche: nur die Routen mit Port-80-Zeichen unten. Lesen ohne Anmeldung, Ändern nach')}{' '}
						<code>POST /api/login</code> {t('(Cookie). POST/PUT nur mit')} <code>Content-Type: application/json</code>.
					</dd>
				</dl>
				<p className="dim small">
					{t('Antworten sind JSON, Zeiten Unix-Sekunden (HbbTV: ms). Fehler:')} <code>{'{ "error": code, "message": text }'}</code>{' '}
					{t('mit HTTP-Status 4xx/5xx; 204 = ohne Inhalt.')}
				</p>
				<pre className="wi-pre">
					{`curl -H "Authorization: Bearer <token>" http://${host}:8090/api/current
curl -H "Authorization: Bearer <token>" -H "Content-Type: application/json" \\
     -d '{"channel":"<id>"}' http://${host}:8090/api/zap
curl -N -H "Authorization: Bearer <token>" http://${host}:8090/api/events`}
				</pre>
			</section>
			<div className="wi-row">
				<input className="wi-input grow" placeholder={t('Routen filtern')} value={filter} onChange={(e) => setFilter(e.target.value)} />
				<span className="dim small nowrap">
					<span className="wi-acc read">80</span> {t('frei lesbar')} <span className="wi-acc login">80</span> {t('mit Anmeldung')}
				</span>
			</div>
			{err && <p className="wi-err">{err}</p>}
			{!routes && !err && <div className="wi-spin static" />}
			{groups.map(([module, list]) => (
				<section key={module} className="wi-apigroup">
					<h3>
						{GROUPS[module] ?? module}
						{(GROUPS[module] ?? module).toLowerCase() !== module && <span className="dim"> · {module}</span>}
					</h3>
					{list.map(({ route, doc }) => (
						<details key={route.method + route.path} className="wi-route">
							<summary>
								<span className={'wi-method ' + route.method.toLowerCase()}>{route.method}</span>
								<code className="wi-path">{route.path}</code>
								{route.webif && (
									<span
										className={'wi-acc ' + route.webif}
										title={
											(route.webif === 'read' ? t('Port 80, ohne Anmeldung') : t('Port 80, mit Anmeldung')) +
											(route.webifOnly ? ': ' + route.webifOnly.join(', ') : '')
										}
									>
										{route.webifOnly ? '80*' : '80'}
									</span>
								)}
								<span className={'wi-sum' + (doc ? '' : ' dim')}>{doc?.summary ?? t('(nicht beschrieben)')}</span>
							</summary>
							{route.webifOnly && (
								<p className="dim small wi-route__only">
									{t('Über Port 80 nur:')} {route.webifOnly.join(', ')}
								</p>
							)}
							{doc && <RouteDetails doc={doc} />}
						</details>
					))}
				</section>
			))}
		</div>
	);
}

function RouteDetails({ doc }: { doc: RouteDoc }) {
	const table = (title: string, m?: Record<string, string>) =>
		m && Object.keys(m).length > 0 ? (
			<>
				<h4>{title}</h4>
				<dl>
					{Object.entries(m).map(([k, v]) => (
						<FieldRow key={k} name={k} text={v} />
					))}
				</dl>
			</>
		) : null;
	return (
		<div className="wi-route__body">
			{table(t('Query'), doc.query)}
			{table(t('JSON-Body'), doc.body)}
			{doc.answer && (
				<>
					<h4>{t('Antwort')}</h4>
					<p>
						<code>{doc.answer}</code>
					</p>
				</>
			)}
			{doc.note && <p className="dim">{doc.note}</p>}
		</div>
	);
}

function FieldRow({ name, text }: { name: string; text: string }) {
	return (
		<>
			<dt>
				<code>{name}</code>
			</dt>
			<dd>{text}</dd>
		</>
	);
}
