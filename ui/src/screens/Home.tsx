/* Home: live preview, what is on, quick access, favourites. */
import { useEffect, useLayoutEffect, useRef, useState } from 'react';
import { CalendarDays, Clapperboard, Disc3, Globe, Heart, Play, RefreshCw, Settings as SettingsIcon, Tv } from 'lucide-react';
import type { LucideIcon } from 'lucide-react';
import type { Channel, NowNext } from '../api/types';
import { useApp, type Screen } from '../lib/store';
import { useActions } from '../nav/NavProvider';
import { Group, Layer, Nav } from '../components/Nav';
import { Badge, ChannelLogo, Clock, Progress, Weather } from '../components/display';
import { hhmm, progress, remaining } from '../lib/format';
import { useNow } from '../lib/hooks';
import { t } from '../lib/i18n';
import { PhoneQr } from '../components/PhoneQr';
import { PowerMenu } from '../components/PowerMenu';
import './Home.css';

interface Tile {
	id: string;
	label: string;
	hint: string;
	icon: LucideIcon;
	to: Screen | 'tv' | 'iptv' | 'power';
	/** shown when a running module offers one of these (docs/MODULES.md) */
	needs?: string[];
}

const TILES: Tile[] = [
	{ id: 'live', label: 'Live-TV', hint: 'Vollbild', icon: Tv, to: 'tv', needs: ['live-tv', 'iptv', 'waiputv'] },
	{ id: 'iptv', label: 'IPTV', hint: 'Sender der Playlists', icon: Globe, to: 'iptv', needs: ['iptv', 'waiputv'] },
	{ id: 'guide', label: 'TV-Programm', hint: 'EPG', icon: CalendarDays, to: { name: 'guide' }, needs: ['epg'] },
	{ id: 'recordings', label: 'Aufnahmen', hint: 'und Timer', icon: Disc3, to: { name: 'recordings', tab: 'recordings' }, needs: ['recordings'] },
	{ id: 'media', label: 'Mediathek', hint: 'Filme & Musik', icon: Clapperboard, to: { name: 'recordings', tab: 'media' }, needs: ['media'] },
	{ id: 'favorites', label: 'Favoriten', hint: 'verwalten', icon: Heart, to: { name: 'favorites' }, needs: ['favorites'] },
	{ id: 'settings', label: 'Einstellungen', hint: 'System', icon: SettingsIcon, to: { name: 'settings' } },
	{ id: 'power', label: 'Neustart', hint: 'und Multiboot', icon: RefreshCw, to: 'power', needs: ['power'] },
];

export function Home() {
	const app = useApp();
	const { api, current, nowNext } = app;
	const nowS = useNow(15000) / 1000;
	const hole = useRef<HTMLDivElement>(null);
	const [favs, setFavs] = useState<Channel[]>([]);
	const [favEpg, setFavEpg] = useState<Record<string, NowNext>>({});

	useEffect(() => {
		api.channels('fav').then(
			(l) => {
				setFavs(l.slice(0, 12));
				return api.nowNext(l.slice(0, 12).map((c) => c.id));
			},
			() => [],
		).then((n) => n && setFavEpg(Object.fromEntries(n.map((x) => [x.channelId, x]))), () => undefined);
		// eslint-disable-next-line react-hooks/exhaustive-deps
	}, [api, app.modules]);

	// scale the picture into the preview while home is open
	useLayoutEffect(() => {
		const el = hole.current;
		if (!el || current?.channel?.radio) return;
		const r = el.getBoundingClientRect();
		api.videoWindow({ x: Math.round(r.left), y: Math.round(r.top), width: Math.round(r.width), height: Math.round(r.height) }).catch(() => undefined);
		return () => {
			api.videoWindow(null).catch(() => undefined);
		};
	}, [api, current?.channel?.radio]);

	// TEXT: the QR code of the phone remote (web interface)
	const [qr, setQr] = useState(false);
	const [power, setPower] = useState(false);
	useActions((e) => {
		if (e.action === 'back' || e.action === 'exit') {
			app.toTv();
			return true;
		}
		if (e.action === 'text' && app.has('webif')) {
			setQr(true);
			return true;
		}
	});

	const open = (to: Tile['to']) => (to === 'tv' ? app.toTv() : to === 'iptv' ? app.toTv('iptv') : to === 'power' ? setPower(true) : app.go(to));
	const ch = current?.channel;
	const now = nowNext?.now;
	const next = nowNext?.next;

	return (
		<Layer priority={5} className="home" help="home">
			<header className="home__top">
				<div className="home__brand">
					<span className="home__logo">evo</span>
				</div>
				<div className="home__status">
					<Weather />
					<Clock date />
				</div>
			</header>

			<section className="home__hero">
				<Nav id="preview" className="home__preview" autoFocus onOk={() => app.toTv()}>
					<div className="home__video" ref={hole}>
						{ch?.radio && (
							<div className="home__radio">
								<ChannelLogo channel={ch} size="lg" />
							</div>
						)}
						{!ch && <div className="home__novideo dim">{t('Kein Sender')}</div>}
					</div>
					<div className="home__preview-info">
						<ChannelLogo channel={ch} size="md" />
						<div className="home__preview-text">
							<span className="home__preview-channel">
								<span className="num dim">{ch?.number}</span> {ch?.name}
								<Badge kind="live">Live</Badge>
							</span>
							<span className="home__preview-title clip">{now?.title ?? t('Keine Programminformationen')}</span>
						</div>
						<span className="home__play">
							<Play />
						</span>
					</div>
					{now && <Progress className="home__preview-progress" value={progress(now.start, now.duration, nowS)} />}
				</Nav>

				<div className="home__now">
					<span className="eyebrow">{t('Läuft gerade')}</span>
					{now ? (
						<>
							<h1 className="home__now-title clip-2">{now.title}</h1>
							<span className="muted num">
								{hhmm(now.start)} – {hhmm(now.start + now.duration)} · {remaining(now.start, now.duration, nowS)}
							</span>
							<p className="home__now-desc clip-3 muted">{now.description}</p>
						</>
					) : (
						<h1 className="home__now-title dim">–</h1>
					)}
					{next && (
						<div className="home__next">
							<span className="eyebrow">{t('Danach')} · {hhmm(next.start)}</span>
							<span className="home__next-title clip">{next.title}</span>
						</div>
					)}
				</div>
			</section>

			<Group id="home-tiles" className="home__tiles">
				{TILES.filter((tile) => !tile.needs || app.has(...tile.needs)).map((tile) => (
					<Nav key={tile.id} id={`tile-${tile.id}`} className="tile" onOk={() => open(tile.to)}>
						<tile.icon className="tile__icon" strokeWidth={1.6} />
						<span className="tile__label">{t(tile.label)}</span>
						<span className="tile__hint">{t(tile.id === 'power' && !app.has('multiboot') ? 'des Receivers' : tile.hint)}</span>
					</Nav>
				))}
			</Group>

			{favs.length > 0 && app.has('favorites') && (
				<section className="home__favs">
					<span className="eyebrow home__row-title">{t('Favoriten')}</span>
					<Group id="home-favs" className="home__fav-row" scroll>
						{favs.map((c) => {
							const n = favEpg[c.id]?.now;
							return (
								<Nav key={c.id} id={`fav-${c.id}`} className={`fcard ${ch?.id === c.id ? 'fcard--on' : ''}`} onOk={() => app.zap(c).then(() => app.toTv())}>
									<ChannelLogo channel={c} size="md" />
									<span className="fcard__text">
										<span className="fcard__name clip">{c.name}</span>
										<span className="fcard__now clip">{n?.title ?? '–'}</span>
										{n && <Progress value={progress(n.start, n.duration, nowS)} />}
									</span>
								</Nav>
							);
						})}
					</Group>
				</section>
			)}
			{power && <PowerMenu onClose={() => setPower(false)} />}
			{qr && <PhoneQr onClose={() => setQr(false)} />}
		</Layer>
	);
}
