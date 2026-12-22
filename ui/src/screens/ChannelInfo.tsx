/* The banner shown on a zap and on INFO; INFO again: details, a third time:
 * TMDB / TheTVDB on the programme that runs now. */
import { KeyRound, Lock, Radio as RadioIcon, Signal as SignalIcon, Star } from 'lucide-react';
import type { Current, EpgEvent, NowNext } from '../api/types';
import { Badge, ChannelLogo, Clock, ColorKeys, Progress, SleepAt, Spinner, Weather } from '../components/display';
import { MetaCast, MetaFacts, MetaImage, ProviderMark, useMeta } from '../components/Meta';
import { hhmm, minutes, progress, remaining } from '../lib/format';
import { useNow } from '../lib/hooks';
import { t } from '../lib/i18n';
import './ChannelInfo.css';

const SOURCE: Record<string, string> = { sat: 'Satellit', cable: 'Kabel', terrestrial: 'DVB-T2', iptv: 'IPTV' };

export function ChannelInfo({ current, nowNext, expanded, meta, favorite }: { current: Current | null; nowNext: NowNext | null; expanded: boolean; meta?: boolean; favorite: boolean }) {
	const ts = useNow(15000) / 1000;
	const ch = current?.channel;
	if (!ch) return null;
	const now = nowNext?.now;
	const next = nowNext?.next;
	const video = current?.video;
	return (
		<div className={`infobar ${expanded ? 'infobar--expanded' : ''} ${meta && now ? 'infobar--meta' : ''}`}>
			<div className="infobar__top">
				<SleepAt />
				<Weather place={false} />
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
							<span className="dim">{SOURCE[ch.source] ? t(SOURCE[ch.source]) : undefined}{ch.position ? ` · ${ch.position}` : ''}{ch.group ? ` · ${ch.group}` : ''}</span>
						</span>
					</div>
				</div>

				<div className="infobar__epg">
					{now ? (
						<>
							<div className="infobar__now">
								<span className="infobar__label">
									<Badge kind="live">{t('Jetzt')}</Badge>
									<span className="num">
										{hhmm(now.start)} – {hhmm(now.start + now.duration)}
									</span>
									<span className="dim">{remaining(now.start, now.duration, ts)}</span>
								</span>
								<span className="infobar__title clip">{now.title}</span>
								{now.subtitle && <span className="infobar__subtitle clip">{now.subtitle}</span>}
								<Progress value={progress(now.start, now.duration, ts)} />
							</div>
							{next && (
								<div className="infobar__next">
									<span className="infobar__label">
										<span className="eyebrow">{t('Danach')}</span>
										<span className="num dim">{hhmm(next.start)}</span>
									</span>
									<span className="infobar__next-title clip">{next.title}</span>
									<span className="dim">{minutes(next.duration)}</span>
								</div>
							)}
						</>
					) : (
						<div className="infobar__noepg dim">{t('Keine Programminformationen')}</div>
					)}
				</div>
			</div>

			{meta && now && <NowMeta event={now} />}

			{expanded && !meta && now && (
				<div className="infobar__details">
					<div className="infobar__desc">
						{now.genre && <span className="eyebrow">{now.genre}{now.rating ? ` · ${t('ab {n}', { n: now.rating })}` : ''}</span>}
						<p className="clip-3">{now.description || t('Keine Beschreibung vorhanden.')}</p>
					</div>
					<div className="infobar__tech">
						{video && (video.width || video.codec) && (
							<span>
								<span className="dim">{t('Bild')}</span> {[video.width ? `${video.width}×${video.height}` : '', video.codec].filter(Boolean).join(' · ')}
							</span>
						)}
						{current?.audio && current.audio.tracks[current.audio.selected] && (
							<span>
								<span className="dim">{t('Ton')}</span> {current.audio.tracks[current.audio.selected].language} · {current.audio.tracks[current.audio.selected].codec}
							</span>
						)}
						{current?.ca && (
							<span className={`infobar__ca infobar__ca--${current.ca.state}`}>
								<KeyRound className="infobar__sig" />{' '}
								{current.ca.state === 'descrambling' && current.ca.ecm
									? `${current.ca.ecm.system ?? current.ca.ecm.caid} · ${current.ca.via ?? ''} · ${current.ca.ecm.reader ?? ''}${current.ca.ecm.ms !== undefined ? ` · ${current.ca.ecm.ms} ms` : ''}`
									: current.ca.state === 'descrambling'
										? current.ca.via
										: current.ca.state === 'waiting'
											? t('Warte auf Entschlüsselung ({caids})', { caids: current.ca.caids.join(', ') })
											: `${t('Nicht entschlüsselt')} · CAID ${current.ca.caids.join(', ')} · ${current.ca.via || t('kein Softcam')}`}
							</span>
						)}
						{current?.hbbtv && current.hbbtv.length > 0 && (
							<span className="clip">
								<span className="dim">HbbTV</span> {current.hbbtv.map((a) => a.name || a.url).join(' · ')}
							</span>
						)}
						{current?.tuner !== undefined && (
							<span>
								<SignalIcon className="infobar__sig" /> Tuner {String.fromCharCode(65 + current.tuner)}{current.remoteTuner && ` · ${current.remoteTuner.box}`}
							</span>
						)}
					</div>
				</div>
			)}

			<ColorKeys className="infobar__keys" red={current?.hbbtv?.length ? 'HbbTV' : undefined} green={t('Tonspur')} yellow={t('Quelle')} blue={t('Schnellauswahl')} />
		</div>
	);
}

/** the third INFO: what TMDB / TheTVDB know about the programme on now */
function NowMeta({ event }: { event: EpgEvent }) {
	const { meta, loading } = useMeta({ title: event.title, subtitle: event.subtitle, eventId: event.id, channelId: event.channelId }, 0);
	if (loading)
		return (
			<div className="infobar__meta-panel infobar__meta-panel--empty">
				<Spinner label={t('Suche Film- und Serieninfos …')} />
			</div>
		);
	if (!meta)
		return (
			<div className="infobar__meta-panel infobar__meta-panel--empty dim">
				{t('Keine Film- oder Serieninfos zu „{title}“ gefunden.', { title: event.title })}
			</div>
		);
	const overview = meta.episode?.overview || meta.overview;
	return (
		<div className="infobar__meta-panel">
			{meta.backdrop && <MetaImage className="infobar__backdrop" src={meta.backdrop} />}
			{meta.poster && <MetaImage className="infobar__poster" src={meta.poster} />}
			<div className="infobar__meta-body">
				<span className="infobar__meta-title clip">
					{meta.title}
					{meta.originalTitle && meta.originalTitle !== meta.title && <span className="dim"> · {meta.originalTitle}</span>}
				</span>
				{meta.episode?.title && <span className="infobar__subtitle clip">{meta.episode.title}</span>}
				<MetaFacts meta={meta} />
				{overview && <p className="infobar__meta-overview">{overview}</p>}
				<MetaCast meta={meta} max={8} />
				<ProviderMark meta={meta} />
			</div>
		</div>
	);
}
