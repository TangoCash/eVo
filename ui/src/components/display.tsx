/* Non-interactive building blocks. */
import { useEffect, useState, type ReactNode } from 'react';
import { AlertTriangle, Cloud, CloudFog, CloudLightning, CloudRain, CloudSnow, Inbox, Sun, Volume1, Volume2, VolumeX, Moon } from 'lucide-react';
import type { LucideIcon } from 'lucide-react';
import type { Channel, Weather as WeatherData } from '../api/types';
import { useApp } from '../lib/store';
import { hhmm, longDate } from '../lib/format';
import { useNow } from '../lib/hooks';
import { t } from '../lib/i18n';
import { Button } from './controls';
import './display.css';

/* ------------------------------------------------------------- logo */

const PALETTE = ['#2f4a6d', '#4a3a6b', '#2d5a55', '#6b3a46', '#5a4a2d', '#2d4f6b', '#53405f', '#3d5a3a'];

function monogram(name: string): string {
	const clean = name.replace(/\s+(HD|UHD|SD|4K|Deutschland)\b/gi, '').trim();
	if (clean.replace(/[^A-Za-z0-9]/g, '').length <= 4 && clean.length <= 6) return clean;
	const words = clean.split(/[\s\-.]+/).filter(Boolean);
	if (words.length === 1) return words[0].slice(0, 3);
	return words
		.slice(0, 3)
		.map((w) => (/^\d/.test(w) ? w : w[0]))
		.join('')
		.toUpperCase();
}

function colorOf(name: string): string {
	let h = 0;
	for (let i = 0; i < name.length; ++i) h = (h * 31 + name.charCodeAt(i)) >>> 0;
	return PALETTE[h % PALETTE.length];
}

export function ChannelLogo({ channel, size = 'md' }: { channel: Channel | null | undefined; size?: 'sm' | 'md' | 'lg' | 'xl' }) {
	const { api } = useApp();
	const [failed, setFailed] = useState(false);
	const url = channel && !failed ? api.logoUrl(channel) : undefined;
	useEffect(() => setFailed(false), [channel?.id]);
	if (!channel) return <span className={`logo logo--${size} logo--empty`} />;
	if (url) {
		return (
			<span className={`logo logo--${size} logo--img`}>
				<img src={url} alt={channel.name} onError={() => setFailed(true)} />
			</span>
		);
	}
	const m = monogram(channel.name);
	return (
		<span className={`logo logo--${size}`} style={{ background: `linear-gradient(135deg, ${colorOf(channel.name)} 0%, var(--c-surface-2) 100%)` }}>
			<span className={`logo__mono ${m.length > 4 ? 'logo__mono--long' : ''}`}>{m}</span>
		</span>
	);
}

/* --------------------------------------------------------- progress */

export function Progress({ value, live, className = '' }: { value: number; live?: boolean; className?: string }) {
	return (
		<span className={`progress ${live ? 'progress--live' : ''} ${className}`}>
			<span className="progress__fill" style={{ transform: `scaleX(${Math.max(0, Math.min(1, value))})` }} />
		</span>
	);
}

/* -------------------------------------------------------- color keys */

export function ColorKeys({ red, green, yellow, blue, className = '' }: { red?: ReactNode; green?: ReactNode; yellow?: ReactNode; blue?: ReactNode; className?: string }) {
	const keys: [string, ReactNode][] = [
		['red', red],
		['green', green],
		['yellow', yellow],
		['blue', blue],
	];
	return (
		<div className={`colorkeys ${className}`}>
			{keys
				.filter(([, l]) => l)
				.map(([c, l]) => (
					<span key={c} className="colorkeys__item">
						<span className={`colorkeys__dot colorkeys__dot--${c}`} />
						{l}
					</span>
				))}
		</div>
	);
}

/* ------------------------------------------------------------ badges */

export function Badge({ children, kind = 'plain' }: { children: ReactNode; kind?: 'plain' | 'live' | 'rec' | 'accent' | 'ok' | 'warn' | 'error' }) {
	return <span className={`badge badge--${kind}`}>{children}</span>;
}

/* ------------------------------------------------------------ states */

export function Spinner({ label }: { label?: string }) {
	return (
		<div className="state state--loading">
			<span className="spinner" />
			{label && <span className="state__text">{label}</span>}
		</div>
	);
}

export function Empty({ icon: Icon = Inbox, title, text, children }: { icon?: LucideIcon; title: string; text?: string; children?: ReactNode }) {
	return (
		<div className="state">
			<span className="state__icon">
				<Icon strokeWidth={1.5} />
			</span>
			<span className="state__title">{title}</span>
			{text && <span className="state__text">{text}</span>}
			{children}
		</div>
	);
}

export function ErrorState({ error, onRetry }: { error: Error; onRetry?: () => void }) {
	return (
		<div className="state state--error">
			<span className="state__icon">
				<AlertTriangle strokeWidth={1.5} />
			</span>
			<span className="state__title">{t('Das hat nicht geklappt')}</span>
			<span className="state__text">{error.message}</span>
			{onRetry && (
				<Button id="retry" variant="primary" onOk={onRetry} autoFocus>
					{t('Erneut versuchen')}
				</Button>
			)}
		</div>
	);
}

/* the loading / error / content switch every list uses */
export function Load<T>({ state, children, label }: { state: { data?: T; error?: Error; loading: boolean; reload: () => void }; children: (d: T) => ReactNode; label?: string }) {
	if (state.data !== undefined) return <>{children(state.data)}</>;
	if (state.error) return <ErrorState error={state.error} onRetry={state.reload} />;
	return <Spinner label={label} />;
}

/* ------------------------------------------------------------- clock */

export function Clock({ date }: { date?: boolean }) {
	const t = useNow();
	return (
		<span className="clock">
			<span className="clock__time num">{hhmm(t / 1000)}</span>
			{date && <span className="clock__date">{longDate(new Date(t))}</span>}
		</span>
	);
}

/* -------------------------------------------------------- sleep timer */

/** the sleep timer's time, while it runs (the infobar) */
export function SleepAt() {
	const { sleepAt } = useApp();
	if (!sleepAt) return null;
	return (
		<span className="sleepat" title={t('Sleeptimer')}>
			<Moon className="sleepat__icon" strokeWidth={1.8} />
			<span className="num">{hhmm(sleepAt)}</span>
		</span>
	);
}

/* ------------------------------------------------------------ weather */

const WEATHER_ICON: Record<WeatherData['condition'], LucideIcon> = { clear: Sun, cloudy: Cloud, rain: CloudRain, snow: CloudSnow, storm: CloudLightning, fog: CloudFog };

/** the weather module's: icon, temperature, place (Home, the infobar) */
export function Weather({ place = true }: { place?: boolean }) {
	const { weather } = useApp();
	if (!weather) return null;
	const Icon = WEATHER_ICON[weather.condition];
	return (
		<span className="weather">
			{Icon && <Icon className="weather__icon" strokeWidth={1.6} />}
			<span className="num">{Math.round(weather.temperature)}°</span>
			{place && <span className="weather__place dim">{weather.location}</span>}
		</span>
	);
}

/* ------------------------------------------------------ volume, toasts */

export function VolumeOsd() {
	const { volume, volumeTick } = useApp();
	const [shown, setShown] = useState(false);
	useEffect(() => {
		if (!volumeTick) return;
		setShown(true);
		const t = window.setTimeout(() => setShown(false), 2200);
		return () => window.clearTimeout(t);
	}, [volumeTick, volume]);
	if (!shown && !volume.muted) return null;
	const Icon = volume.muted ? VolumeX : volume.volume < 40 ? Volume1 : Volume2;
	return (
		<div className={`volume ${shown ? '' : 'volume--muted-only'}`}>
			<Icon className="volume__icon" />
			{shown && (
				<>
					<span className="volume__bar">
						<span className="volume__fill" style={{ transform: `scaleY(${volume.muted ? 0 : volume.volume / 100})` }} />
					</span>
					<span className="volume__value num">{volume.muted ? '–' : volume.volume}</span>
				</>
			)}
		</div>
	);
}

export function Toasts() {
	const { toasts } = useApp();
	return (
		<div className="toasts">
			{toasts.map((t) => (
				<div key={t.id} className={`toast toast--${t.kind}`}>
					{t.text}
				</div>
			))}
		</div>
	);
}

export function time(t: number) {
	return <span className="num">{hhmm(t)}</span>;
}
