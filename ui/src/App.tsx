import { SleepTimer } from './components/SleepTimer';
import { useEffect, useState } from 'react';
import type { Backend } from './api/backend';
import { NavProvider, useActions } from './nav/NavProvider';
import { AppProvider, useApp } from './lib/store';
import { Toasts, VolumeOsd } from './components/display';
import { Confirm, Dialog } from './components/Dialog';
import { Button } from './components/controls';
import { Layer, Nav } from './components/Nav';
import { hhmm } from './lib/format';
import { useNow } from './lib/hooks';
import { useFrontClock } from './lib/frontClock';
import { LiveTV } from './screens/LiveTV';
import { Home } from './screens/Home';
import { Guide } from './screens/Guide';
import { Recordings } from './screens/Recordings';
import { Favorites } from './screens/Favorites';
import { IPTVManager } from './screens/IPTVManager';
import { Settings } from './screens/Settings';
import { HelpOverlay, helpTopic } from './components/Help';
import { CiMenu } from './components/CiMenu';
import { t } from './lib/i18n';
import { modeLabel } from './lib/videomode';
import './App.css';

export function App({ api }: { api: Backend }) {
	return (
		<NavProvider>
			<AppProvider api={api}>
				<LangShell />
			</AppProvider>
		</NavProvider>
	);
}

/* a change of the language remounts the screens: every text is translated
   while rendering, memoised parts included; the screen stack (AppProvider)
   stays */
function LangShell() {
	const { lang } = useApp();
	return <Shell key={lang} />;
}

function Shell() {
	const app = useApp();
	useSplashOut(app.current !== null);
	useFrontClock(app.api, app.has('frontpanel') && !app.hbbtv);
	const { screen } = app;
	const [standby, setStandby] = useState(false);
	const [help, setHelp] = useState<string | null>(null);
	const [sleep, setSleep] = useState(false);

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
			case 'recordings':
			case 'timers':
				if (!app.has('recordings')) return false;
				if (screen.name === 'recordings' && screen.tab === e.action) app.toTv();
				else app.go({ name: 'recordings', tab: e.action });
				return true;
			case 'fav':
				app.toTv('tv', 'fav');
				return true;
			case 'aspect':
				if (!app.has('stbproc')) return false;
				if (!e.repeat) nextPolicy(app);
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
			case 'av':
				// live TV ↔ the box's HDMI input; without one TV held is TV
				if (app.has('hdmi-in')) app.toggleHdmiIn();
				else app.toTv();
				return true;
			case 'record':
				if (!app.has('recordings')) return false;
				app.api.recordNow().then(
					() => app.toast(t('Aufnahme gestartet'), 'ok'),
					(err) => app.toast(t('Aufnahme nicht gestartet: {error}', { error: err.message }), 'error'),
				);
				return true;
			case 'power':
				setStandby(true);
				return true;
			case 'sleep':
				setSleep(true);
				return true;
			case 'help':
				if (!app.has('help')) return app.toast(t('Hilfe ist nicht verfügbar')), true;
				setHelp(helpTopic(screen));
				return true;
		}
	}, true, true);

	return (
		// an HbbTV application lies above this page (its own view in
		// evo-browser): nothing of the page shows through it meanwhile
		<div className="app" style={app.hbbtv ? { visibility: 'hidden' } : undefined}>
			<LiveTV active={screen.name === 'tv'} request={screen.name === 'tv' ? screen : undefined} />
			{screen.name === 'home' && <Home />}
			{screen.name === 'guide' && <Guide channelId={screen.channelId} search={screen.search} />}
			{screen.name === 'recordings' && <Recordings key={screen.tab} tab={screen.tab} />}
			{screen.name === 'favorites' && <Favorites />}
			{screen.name === 'iptv' && <IPTVManager />}
			{screen.name === 'settings' && <Settings section={screen.section} />}
			{app.api.kind === 'mock' && <div className="mock-badge">{t('Demo-Daten')}</div>}
			<VolumeOsd />
			<Toasts />
			{app.standby && <StandbyScreen />}
			{standby && (
				<Confirm
					title={t('In Standby schalten?')}
					text={t('Laufende Aufnahmen werden fortgesetzt.')}
					confirm={t('Standby')}
					confirmAction="power"
					onCancel={() => setStandby(false)}
					onConfirm={() => {
						setStandby(false);
						app.api.system('standby').catch((err) => app.toast(err.message, 'error'));
					}}
				/>
			)}
			<VideoModeConfirm />
			<CiMenu />
			{sleep && <SleepTimer onClose={() => setSleep(false)} />}
			{help && <HelpOverlay topic={help} onClose={() => setHelp(null)} />}
		</div>
	);
}

/* The picture format key: how 4:3 programmes fill the screen, one choice of
 * the driver after the other (Bild & Ton → Erweitert has the same setting). */
function nextPolicy(app: ReturnType<typeof useApp>) {
	app.api
		.stbProc()
		.then(async ({ items }) => {
			const p = items.find((i) => i.id === 'policy');
			if (!p?.choices?.length) return;
			const next = p.choices[(p.choices.findIndex((c) => c.value === p.value) + 1) % p.choices.length];
			await app.api.setStbProc({ policy: next.value });
			app.toast(`${t(p.label)}: ${t(next.label)}`, 'info', { key: 'aspect' });
		})
		.catch((err) => app.toast(err.message, 'error'));
}

/* A changed resolution waits for a yes (system module): a mode the TV
 * cannot show would leave a black screen, evod goes back by itself when the
 * time is up. Asked here, not in the settings: when the interface's size
 * changes with the mode the browser starts anew, and this asks again. */
function VideoModeConfirm() {
	const app = useApp();
	const [left, setLeft] = useState(0);
	const [mode, setMode] = useState('');
	useEffect(() => {
		app.api.systemSettings().then((s) => {
			setLeft(s.resolutionPending ?? 0);
			setMode(s.videoMode ?? '');
		}, () => undefined);
		return app.api.subscribe((e) => {
			if (e.type !== 'videomode') return;
			setLeft(e.pending);
			setMode(e.mode);
		});
	}, [app.api]);
	// counts down here; evod has the deadline and says so with an event
	useEffect(() => {
		if (left <= 0) return;
		const t = setTimeout(() => setLeft((s) => s - 1), 1000);
		return () => clearTimeout(t);
	}, [left]);
	if (left <= 0) return null;
	const answer = (a: 'confirm' | 'revert') => {
		setLeft(0);
		app.api.resolution(a).catch((err) => app.toast(err.message, 'error'));
	};
	return (
		<Dialog
			title={t('Bild in Ordnung?')}
			narrow
			onClose={() => answer('revert')}
			footer={
				<>
					<Button id="mode-revert" onOk={() => answer('revert')}>
						{t('Zurück')}
					</Button>
					<Button id="mode-keep" variant="primary" onOk={() => answer('confirm')} autoFocus>
						{t('Behalten')}
					</Button>
				</>
			}
		>
			<p className="dialog__text">
				{t('Die Box gibt jetzt {mode} aus. Ohne Bestätigung schaltet sie in {left} s zurück.')
					.split(/(\{mode\}|\{left\})/)
					.map((part, i) =>
						part === '{mode}' ? (
							<span key={i} className="num">
								{modeLabel(mode)}
							</span>
						) : part === '{left}' ? (
							<span key={i} className="num">
								{left}
							</span>
						) : (
							part
						),
					)}
			</p>
		</Dialog>
	);
}

/* the eVo splash of index.html (public/splash.css): fades out once the
 * first state is there (what plays), but not before it stood 2.5 s since
 * the page began (else it only flashes up); without a state after 8 s.
 * In any case the V finishes its turn first */
const SPLASH_MIN_MS = 2500;
function useSplashOut(ready: boolean) {
	useEffect(() => {
		const el = document.getElementById('splash');
		if (!el) return;
		let stopped = false;
		const out = () => {
			if (stopped) return;
			el.classList.add('splash--out');
			setTimeout(() => el.remove(), 500);
		};
		const t = setTimeout(
			() => {
				const turns = el.querySelector('.splash__v')?.getAnimations() ?? [];
				Promise.all(turns.map((a) => a.finished)).then(out, out);
			},
			ready ? Math.max(0, SPLASH_MIN_MS - performance.now()) : 8000,
		);
		return () => {
			stopped = true;
			clearTimeout(t);
		};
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
