/* Full-screen TV: the picture is the video plane behind this transparent
 * layer. Everything here is an overlay that comes and goes.
 *
 *   OK / LEFT        channel list          CH± / UP DOWN   zap
 *   INFO             banner, twice: details, three times: TMDB 0–9           zap by number
 *   BACK             previous channel       FAV / RADIO    list of those
 *   red / green      audio / subtitles      yellow         switch source
 *   blue             favourite on/off       REC            record (to the programme's end)
 *
 *   PIP (⏮)           picture in picture on/off   PIP swap (⏭)   swap it with live TV
 *
 * While a recording, file or stream plays (current.playback): LEFT/RIGHT
 * −15/+30 s, UP/DOWN and CH± ±5 min, ⏪/⏩ ∓/±2 min, PLAY/PAUSE, STOP or
 * BACK ends it (the box plays the channel again), OK/INFO the bar.
 */
import { useEffect, useRef, useState } from 'react';
import { AudioLines, Lock, Radio as RadioIcon, SignalZero, WifiOff } from 'lucide-react';
import type { Channel, PipState } from '../api/types';
import { useApp } from '../lib/store';
import { useActions } from '../nav/NavProvider';
import { Layer } from '../components/Nav';
import { ChannelLogo } from '../components/display';
import { Picker } from '../components/controls';
import { t } from '../lib/i18n';
import { ChannelInfo } from './ChannelInfo';
import { ChannelList } from './ChannelList';
import { PlaybackBar } from './PlaybackBar';
import './LiveTV.css';

export function LiveTV({ active }: { active: boolean }) {
	const app = useApp();
	const { api, current, nowNext, settings, infobarTick, favorites, pip } = app;
	const [banner, setBanner] = useState<'off' | 'on' | 'expanded' | 'meta'>('off');
	const [list, setList] = useState<null | { radio: boolean; bouquet?: string }>(null);
	const [digits, setDigits] = useState('');
	const [audioPicker, setAudioPicker] = useState(false);
	const [sourcePicker, setSourcePicker] = useState(false);
	const previous = useRef<{ last?: string; now?: string }>({});
	// a zap made from inside the open channel list: its notice may show
	const [zappedInList, setZappedInList] = useState(false);
	const bannerTimer = useRef<number>();
	// the playback bar: shown after each key, kept while paused
	const [pbar, setPbar] = useState<{ note?: string } | null>(null);
	const pbarTimer = useRef<number>();
	// files and recordings; an IPTV channel is live TV (zap keys, infobar)
	const playback = current?.playback?.active && current.state !== 'iptv' ? current.playback : undefined;
	const digitTimer = useRef<number>();
	// the PIP's channel name: a few seconds after it changes, and with the banner
	const [pipLabel, setPipLabel] = useState(false);
	useEffect(() => {
		if (!pip?.active) return;
		setPipLabel(true);
		const timer = window.setTimeout(() => setPipLabel(false), 5000);
		return () => window.clearTimeout(timer);
	}, [pip?.active, pip?.channel?.id]);

	// remember the channel before the current one, for BACK
	useEffect(() => {
		const id = current?.channel?.id;
		if (id && id !== previous.current.now) {
			previous.current = { last: previous.current.now, now: id };
		}
	}, [current?.channel?.id]);

	// over the channel list the notice only gets in the way while browsing —
	// it shows again once the user zaps from the list
	useEffect(() => setZappedInList(false), [list]);
	const listOpen = useRef(false);
	listOpen.current = !!list;
	useEffect(() => {
		if (listOpen.current) setZappedInList(true);
	}, [current?.channel?.id]);

	// the banner shows on every zap and hides on its own — after
	// infobarSeconds, or with 0 ("bis zur nächsten Taste") on the next key
	// that does not show it itself (see the key handler)
	const hideBannerLater = (seconds: number) => {
		window.clearTimeout(bannerTimer.current);
		if (seconds > 0) bannerTimer.current = window.setTimeout(() => setBanner('off'), seconds * 1000);
	};
	useEffect(() => {
		if (!infobarTick || !active) return;
		setBanner((b) => (b === 'expanded' || b === 'meta' ? b : 'on'));
		hideBannerLater(settings.infobarSeconds);
		// eslint-disable-next-line react-hooks/exhaustive-deps
	}, [infobarTick, active, settings.infobarSeconds]);

	// back on TV: full-screen picture, no banner left over
	useEffect(() => {
		if (active) api.videoWindow(null).catch(() => undefined);
		else {
			setBanner('off');
			setList(null);
		}
	}, [active, api]);

	const showBanner = (stage: 'on' | 'expanded' | 'meta' = 'on') => {
		setBanner(stage);
		hideBannerLater(stage === 'meta' ? 20 : stage === 'expanded' ? 12 : settings.infobarSeconds);
	};

	const showPbar = (note?: string, keep = false) => {
		setPbar({ note });
		window.clearTimeout(pbarTimer.current);
		if (!keep) pbarTimer.current = window.setTimeout(() => setPbar(null), 5000);
	};
	// a playback starts with its bar; it goes with the playback
	useEffect(() => {
		if (playback && active) showPbar();
		if (!playback) setPbar(null);
		// eslint-disable-next-line react-hooks/exhaustive-deps
	}, [!!playback, playback?.title, active]);

	const seek = (sec: number) => {
		const label = `${sec < 0 ? '−' : '+'}${Math.abs(sec) >= 60 ? t('{n} Min.', { n: Math.abs(sec) / 60 }) : `${Math.abs(sec)} s`}`;
		showPbar(label);
		api.seek(sec).catch((e) => app.toast(e.message, 'error'));
	};

	const playbackKey = (action: string): boolean => {
		switch (action) {
			case 'left':
				return seek(-15), true;
			case 'right':
				return seek(30), true;
			case 'up':
			case 'chUp':
				return seek(300), true;
			case 'down':
			case 'chDown':
				return seek(-300), true;
			case 'rewind':
				return seek(-120), true;
			case 'forward':
				return seek(120), true;
			case 'playPause':
				api.playbackControl('toggle').then(
					(p) => showPbar(p.paused ? t('Pause') : undefined, !!p.paused),
					(e) => app.toast(e.message, 'error'),
				);
				return true;
			case 'ok':
			case 'info':
				if (pbar) setPbar(null);
				else showPbar();
				return true;
			case 'back':
				if (pbar) return setPbar(null), true;
				api.stopPlayback().catch((e) => app.toast(e.message, 'error'));
				return true;
			case 'stop':
				api.stopPlayback().catch((e) => app.toast(e.message, 'error'));
				return true;
			case 'exit':
				setPbar(null);
				return true;
		}
		return false;
	};

	const commitDigits = (text: string) => {
		window.clearTimeout(digitTimer.current);
		setDigits('');
		const n = Number(text);
		const radio = !!current?.channel?.radio;
		const source = current?.channel?.source;
		// the number in the list the current channel is from, else any
		api.bouquets(radio)
			.then(async (bq) => {
				const all = bq.find((b) => b.kind === 'all') ?? bq[0];
				const chans = await api.channels(all.id);
				const hit = chans.find((c) => c.number === n && c.source === source) ?? chans.find((c) => c.number === n);
				if (hit) app.zap(hit);
				else app.toast(t('Kein Sender mit der Nummer {n}', { n }));
			})
			.catch((e) => app.toast(e.message, 'error'));
	};

	useActions((e) => {
		if (!active || list) return;
		if (playback && playbackKey(e.action)) return true;
		// a banner kept "until the next key": this key hides it, unless it
		// shows the banner itself (zapping, INFO, RIGHT) or only changes the
		// volume; then it does what it does
		if (banner === 'on' && settings.infobarSeconds === 0 && !['info', 'right', 'up', 'down', 'chUp', 'chDown', 'digit', 'volUp', 'volDown', 'mute', 'help'].includes(e.action)) {
			setBanner('off');
			if (e.action === 'back' || e.action === 'exit') return true;
		}
		switch (e.action) {
			case 'ok':
			case 'left':
				setBanner('off');
				setList({ radio: !!current?.channel?.radio });
				return true;
			case 'fav':
				setBanner('off');
				setList({ radio: false, bouquet: 'fav' });
				return true;
			case 'radio':
				setBanner('off');
				setList({ radio: !current?.channel?.radio });
				return true;
			case 'up':
			case 'chUp':
				app.zapStep(1);
				return true;
			case 'down':
			case 'chDown':
				app.zapStep(-1);
				return true;
			case 'right':
				showBanner();
				return true;
			case 'info':
				// banner, details, TMDB / TheTVDB (with a programme and a provider), off
				if (banner === 'off') showBanner('on');
				else if (banner === 'on') showBanner('expanded');
				else if (banner === 'expanded' && nowNext?.now && app.has('tmdb', 'tvdb')) showBanner('meta');
				else setBanner('off');
				return true;
			case 'back':
				if (banner !== 'off') return setBanner('off'), true;
				if (previous.current.last) app.zap(previous.current.last);
				return true;
			case 'exit':
				setBanner('off');
				return true;
			case 'digit': {
				const text = (digits + e.digit).slice(0, 4);
				setDigits(text);
				window.clearTimeout(digitTimer.current);
				digitTimer.current = window.setTimeout(() => commitDigits(text), settings.zapDigitsSeconds * 1000);
				return true;
			}
			case 'red':
				if (current?.audio?.tracks.length) setAudioPicker(true);
				else app.toast(t('Keine weiteren Tonspuren'));
				return true;
			case 'green':
				app.toast(current?.subtitles?.tracks.length ? t('Untertitel folgen in einer späteren Version') : t('Keine Untertitel verfügbar'));
				return true;
			case 'yellow':
				setSourcePicker(true);
				return true;
			case 'blue':
				if (current?.channel) app.toggleFavorite(current.channel);
				return true;
			case 'pip':
				if (!app.has('pip')) return app.toast(t('Bild im Bild ist nicht verfügbar')), true;
				app.togglePip();
				return true;
			case 'pipSwap':
				if (!app.has('pip')) return app.toast(t('Bild im Bild ist nicht verfügbar')), true;
				app.swapPip();
				return true;
			case 'record':
				if (!app.has('recordings')) return app.toast(t('Aufnahmen sind nicht verfügbar')), true;
				api.recordNow().then(
					() => app.toast(current?.channel?.name ? t('Aufnahme von {name} gestartet', { name: current.channel.name }) : t('Aufnahme von diesem Sender gestartet'), 'ok'),
					(e) => app.toast(e.message, 'error'),
				);
				return true;
		}
	});

	// OK while typing digits zaps at once
	useActions(
		(e) => {
			if (digits && e.action === 'ok') {
				commitDigits(digits);
				return true;
			}
		},
		active && !!digits,
	);

	const ch: Channel | null | undefined = current?.channel;
	// encrypted channels: the notice only when the CA module reports no key
	// (or there is none); while the softcam works on it, or descrambles, the
	// picture is coming
	const ca = current?.ca;
	const problem = current?.problem === 'scrambled' && ca && ca.state !== 'failed' ? undefined : current?.problem;
	const iptv = current?.channel?.source === 'iptv';

	return (
		<Layer priority={active ? 1 : -1} className="livetv" help={playback ? 'tv/playback' : banner !== 'off' ? 'tv/banner' : ch?.radio ? 'tv/radio' : 'tv'}>
			{ch?.radio && (
				<div className="livetv__radio">
					<ChannelLogo channel={ch} size="xl" />
					<div className="livetv__radio-name">{ch.name}</div>
					{nowNext?.now && <div className="livetv__radio-now muted">{nowNext.now.title}</div>}
					<RadioIcon className="livetv__radio-icon" />
				</div>
			)}

			{problem && active && !audioPicker && !sourcePicker && (!list || zappedInList) && (
				<div className={`livetv__problem ${list ? 'livetv__problem--side' : ''}`}>
					{/* stream-error: an IPTV address does not answer, or a DVB
					    service is not in the PAT / has no PMT (part-time channels) */}
					{problem === 'scrambled' ? <Lock /> : problem === 'stream-error' ? <WifiOff /> : <SignalZero />}
					<span className="livetv__problem-title">
						{problem === 'scrambled' ? t('Sender verschlüsselt') : problem === 'stream-error' ? (iptv ? t('Stream nicht erreichbar') : t('Sender nicht auf Sendung')) : problem === 'no-tuner' ? t('Kein freier Tuner') : t('Kein Signal')}
					</span>
					<span className="muted">
						{problem === 'scrambled'
							? ca
								? ca.via
									? t('{via} hat keinen Schlüssel geliefert (CAID {caids}).', { via: ca.via, caids: `${ca.caids.slice(0, 3).join(', ')}${ca.caids.length > 3 ? ', …' : ''}` })
									: t('Kein Softcam verbunden – unter Einstellungen → Entschlüsselung starten.')
								: t('Für diesen Sender wird eine Entschlüsselung benötigt.')
							: problem === 'stream-error'
								? iptv
									? t('Die Adresse des Senders antwortet nicht.')
									: t('Der Sender ist auf dem Transponder gerade nicht zu finden – Teilzeitsender oder geänderte Belegung.')
								: problem === 'no-tuner'
									? t('Alle Tuner sind durch Aufnahmen belegt.')
									: t('Bitte Antennenkabel und Tunereinstellungen prüfen.')}
					</span>
				</div>
			)}

			{active && playback && pbar && !list && !audioPicker && <PlaybackBar initial={playback} note={pbar.note} />}

			{active && !playback && banner !== 'off' && !list && <ChannelInfo current={current} nowNext={nowNext} expanded={banner === 'expanded'} meta={banner === 'meta'} favorite={!!ch && favorites.has(ch.id)} />}

			{/* at the bottom the banner lies over the window: no frame then */}
			{active && pip?.active && !(banner !== 'off' && pip.position.startsWith('bottom')) && <PipFrame pip={pip} label={banner !== 'off' || pipLabel} />}

			{digits && (
				<div className="livetv__digits num">
					{digits}
					<span className="livetv__digits-cursor" />
				</div>
			)}

			{active && list && <ChannelList key={list.radio ? 'radio' : 'tv'} radio={list.radio} initialBouquet={list.bouquet} onClose={() => setList(null)} onRadio={() => setList({ radio: !list.radio })} />}

			{audioPicker && current?.audio && (
				<Picker
					title={
						<>
							<AudioLines className="livetv__picker-icon" /> {t('Tonspur')}
						</>
					}
					options={current.audio.tracks.map((tr) => ({ value: tr.id, label: `${tr.language} · ${tr.codec}` }))}
					value={current.audio.tracks[current.audio.selected]?.id}
					onClose={() => setAudioPicker(false)}
					onPick={(id) => {
						setAudioPicker(false);
						api.selectAudio(id).catch((e) => app.toast(e.message, 'error'));
					}}
				/>
			)}
			{sourcePicker && (
				<Picker
					title={t('Empfangsart')}
					options={[
						{ value: 'src-sat', label: t('Satellit') },
						{ value: 'src-cable', label: t('Kabel') },
						{ value: 'src-terrestrial', label: 'DVB-T2' },
						{ value: 'src-iptv', label: 'IPTV' },
					]}
					onClose={() => setSourcePicker(false)}
					onPick={(b) => {
						setSourcePicker(false);
						setList({ radio: false, bouquet: b });
					}}
				/>
			)}
		</Layer>
	);
}

/* The PIP itself is the second video plane under this page; the page only
 * draws a frame around its window and the channel's name. */
function PipFrame({ pip, label }: { pip: PipState; label: boolean }) {
	const w = pip.window;
	const pct = (v: number, of: number) => `${(v / of) * 100}%`;
	const bottom = pip.position.startsWith('bottom');
	return (
		<div
			className="livetv__pip"
			style={{ left: pct(w.x, w.planeWidth), top: pct(w.y, w.planeHeight), width: pct(w.width, w.planeWidth), height: pct(w.height, w.planeHeight) }}
		>
			{label && pip.channel && (
				<div className={`livetv__pip-label ${bottom ? 'livetv__pip-label--above' : ''}`}>
					<span className="num">{pip.channel.number}</span> {pip.channel.name}
				</div>
			)}
		</div>
	);
}
