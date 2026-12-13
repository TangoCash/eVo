import { useEffect, useState } from 'react';
import type { Backend } from './api/backend';
import { NavProvider, useActions } from './nav/NavProvider';
import { AppProvider, useApp } from './lib/store';
import { Toasts, VolumeOsd } from './components/display';
import { Confirm } from './components/Dialog';
import { Layer, Nav } from './components/Nav';
import { hhmm } from './lib/format';
import { useNow } from './lib/hooks';
import { LiveTV } from './screens/LiveTV';
import { Home } from './screens/Home';
import { Guide } from './screens/Guide';
import { Recordings } from './screens/Recordings';
import { Favorites } from './screens/Favorites';
import { IPTVManager } from './screens/IPTVManager';
import { Settings } from './screens/Settings';
import './App.css';

export function App({ api }: { api: Backend }) {
	return (
		<NavProvider>
			<AppProvider api={api}>
				<Shell />
			</AppProvider>
		</NavProvider>
	);
}

function Shell() {
	const app = useApp();
	useSplashOut(app.current !== null);
	const { screen } = app;
	const [standby, setStandby] = useState(false);

	// keys no screen took
	useActions((e) => {
		switch (e.action) {
			case 'menu':
				if (screen.name === 'home') app.toTv();
				else app.go({ name: 'home' });
				return true;
			case 'exit':
				app.toTv();
				return true;
			case 'back':
				if (screen.name !== 'tv') app.back();
				return true;
			case 'guide':
				if (!app.has('epg')) return false;
				app.go({ name: 'guide' });
				return true;
			case 'volUp':
				app.changeVolume(e.repeat ? 3 : 2);
				return true;
			case 'volDown':
				app.changeVolume(e.repeat ? -3 : -2);
				return true;
			case 'mute':
				app.toggleMute();
				return true;
			case 'tv':
				app.toTv();
				return true;
			case 'record':
				if (!app.has('recordings')) return false;
				app.api.recordNow().then(
					() => app.toast('Aufnahme gestartet', 'ok'),
					(err) => app.toast(`Aufnahme nicht gestartet: ${err.message}`, 'error'),
				);
				return true;
			case 'power':
				setStandby(true);
				return true;
		}
	}, true, true);

	return (
		<div className="app">
			<LiveTV active={screen.name === 'tv'} />
			{screen.name === 'home' && <Home />}
			{screen.name === 'guide' && <Guide channelId={screen.channelId} search={screen.search} />}
			{screen.name === 'recordings' && <Recordings tab={screen.tab} />}
			{screen.name === 'favorites' && <Favorites />}
			{screen.name === 'iptv' && <IPTVManager />}
			{screen.name === 'settings' && <Settings section={screen.section} />}
			{app.api.kind === 'mock' && <div className="mock-badge">Demo-Daten</div>}
			<VolumeOsd />
			<Toasts />
			{app.standby && <StandbyScreen />}
			{standby && (
				<Confirm
					title="In Standby schalten?"
					text="Laufende Aufnahmen werden fortgesetzt."
					confirm="Standby"
					confirmAction="power"
					onCancel={() => setStandby(false)}
					onConfirm={() => {
						setStandby(false);
						app.api.system('standby').catch((err) => app.toast(err.message, 'error'));
					}}
				/>
			)}
		</div>
	);
}

/* the eVo splash of index.html (public/splash.css): fades out once the
 * first state is there (what plays), but not before it stood 2.5 s since
 * the page began (else it only flashes up); at the latest after 8 s */
const SPLASH_MIN_MS = 2500;
function useSplashOut(ready: boolean) {
	useEffect(() => {
		const el = document.getElementById('splash');
		if (!el) return;
		const out = () => {
			el.classList.add('splash--out');
			setTimeout(() => el.remove(), 500);
		};
		const t = setTimeout(out, ready ? Math.max(0, SPLASH_MIN_MS - performance.now()) : 8000);
		return () => clearTimeout(t);
	}, [ready]);
}

/* standby: dark, a dim clock; it takes every key — POWER wakes the box */
function StandbyScreen() {
	const app = useApp();
	const t = useNow(30000);
	return (
		<Layer priority={1000} className="standby">
			<Nav
				id="standby"
				autoFocus
				className="standby__catch"
				onAction={(e) => {
					if (e.action === 'power') app.api.system('wakeup').catch((err) => app.toast(err.message, 'error'));
					return true;
				}}
			>
				<span className="standby__clock num">{hhmm(t / 1000)}</span>
			</Nav>
		</Layer>
	);
}
