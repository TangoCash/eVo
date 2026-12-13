/* The banner shown on a zap and on INFO. */
import { KeyRound, Lock, Radio as RadioIcon, Signal as SignalIcon, Star } from 'lucide-react';
import type { Current, NowNext } from '../api/types';
import { Badge, ChannelLogo, Clock, ColorKeys, Progress } from '../components/display';
import { hhmm, minutes, progress, remaining } from '../lib/format';
import { useNow } from '../lib/hooks';
import './ChannelInfo.css';

const SOURCE: Record<string, string> = { sat: 'Satellit', cable: 'Kabel', terrestrial: 'DVB-T2', iptv: 'IPTV' };

export function ChannelInfo({ current, nowNext, expanded, favorite }: { current: Current | null; nowNext: NowNext | null; expanded: boolean; favorite: boolean }) {
	const t = useNow(15000) / 1000;
	const ch = current?.channel;
	if (!ch) return null;
	const now = nowNext?.now;
	const next = nowNext?.next;
	const video = current?.video;
	return (
		<div className={`infobar ${expanded ? 'infobar--expanded' : ''}`}>
			<div className="infobar__top">
				<Clock date />
			</div>
			<div className="infobar__panel">
				<div className="infobar__channel">
					<ChannelLogo channel={ch} size="xl" />
					<div className="infobar__ident">
						<span className="infobar__number num">{ch.number}</span>
						<span className="infobar__name clip">{ch.name}</span>
						<span className="infobar__meta">
							{ch.radio && (
								<Badge>
									<RadioIcon /> Radio
								</Badge>
							)}
							{ch.uhd ? <Badge kind="accent">UHD</Badge> : ch.hd ? <Badge kind="accent">HD</Badge> : null}
							{ch.encrypted && (
								<Badge>
									<Lock />
								</Badge>
							)}
							{current?.hbbtv && current.hbbtv.length > 0 && <Badge>HbbTV</Badge>}
							{favorite && (
								<Badge kind="warn">
									<Star />
								</Badge>
							)}
							<span className="dim">{SOURCE[ch.source]}{ch.position ? ` · ${ch.position}` : ''}{ch.group ? ` · ${ch.group}` : ''}</span>
						</span>
					</div>
				</div>

				<div className="infobar__epg">
					{now ? (
						<>
							<div className="infobar__now">
								<span className="infobar__label">
									<Badge kind="live">Jetzt</Badge>
									<span className="num">
										{hhmm(now.start)} – {hhmm(now.start + now.duration)}
									</span>
									<span className="dim">{remaining(now.start, now.duration, t)}</span>
								</span>
								<span className="infobar__title clip">{now.title}</span>
								{now.subtitle && <span className="infobar__subtitle clip">{now.subtitle}</span>}
								<Progress value={progress(now.start, now.duration, t)} />
							</div>
							{next && (
								<div className="infobar__next">
									<span className="infobar__label">
										<span className="eyebrow">Danach</span>
										<span className="num dim">{hhmm(next.start)}</span>
									</span>
									<span className="infobar__next-title clip">{next.title}</span>
									<span className="dim">{minutes(next.duration)}</span>
								</div>
							)}
						</>
					) : (
						<div className="infobar__noepg dim">Keine Programminformationen</div>
					)}
				</div>
			</div>

			{expanded && now && (
				<div className="infobar__details">
					<div className="infobar__desc">
						{now.genre && <span className="eyebrow">{now.genre}{now.rating ? ` · ab ${now.rating}` : ''}</span>}
						<p className="clip-3">{now.description || 'Keine Beschreibung vorhanden.'}</p>
					</div>
					<div className="infobar__tech">
						{video && (
							<span>
								<span className="dim">Bild</span> {video.width}×{video.height}
								{video.codec ? ` · ${video.codec}` : ''}
							</span>
						)}
						{current?.audio && current.audio.tracks[current.audio.selected] && (
							<span>
								<span className="dim">Ton</span> {current.audio.tracks[current.audio.selected].language} · {current.audio.tracks[current.audio.selected].codec}
							</span>
						)}
						{current?.ca && (
							<span className={`infobar__ca infobar__ca--${current.ca.state}`}>
								<KeyRound className="infobar__sig" />{' '}
								{current.ca.state === 'descrambling' && current.ca.ecm
									? `${current.ca.ecm.system ?? current.ca.ecm.caid} · ${current.ca.via ?? ''} · ${current.ca.ecm.reader ?? ''}${current.ca.ecm.ms !== undefined ? ` · ${current.ca.ecm.ms} ms` : ''}`
									: current.ca.state === 'waiting'
										? `Warte auf Entschlüsselung (${current.ca.caids.join(', ')})`
										: `Nicht entschlüsselt · CAID ${current.ca.caids.join(', ')}${current.ca.via ? ` · ${current.ca.via}` : ' · kein Softcam'}`}
							</span>
						)}
						{current?.hbbtv && current.hbbtv.length > 0 && (
							<span className="clip">
								<span className="dim">HbbTV</span> {current.hbbtv.map((a) => a.name || a.url).join(' · ')}
							</span>
						)}
						{current?.tuner !== undefined && (
							<span>
								<SignalIcon className="infobar__sig" /> Tuner {String.fromCharCode(65 + current.tuner)}
							</span>
						)}
					</div>
				</div>
			)}

			<ColorKeys className="infobar__keys" red="Tonspur" green="Untertitel" yellow="Quelle" blue={favorite ? 'Favorit entfernen' : 'Favorit'} />
		</div>
	);
}
