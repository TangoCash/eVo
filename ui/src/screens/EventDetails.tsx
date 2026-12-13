/* What a programme is, and what can be done with it. */
import { AlarmClock, CircleDot, Play } from 'lucide-react';
import type { Channel, EpgEvent } from '../api/types';
import { useApp } from '../lib/store';
import { Dialog } from '../components/Dialog';
import { Button } from '../components/controls';
import { Badge, ChannelLogo, Progress } from '../components/display';
import { MetaCast, MetaFacts, MetaImage, ProviderMark, useMeta } from '../components/Meta';
import { dayLabel, hhmm, minutes, progress } from '../lib/format';
import { t } from '../lib/i18n';
import './EventDetails.css';

export function EventDetails({ event, channel, onClose }: { event: EpgEvent; channel?: Channel; onClose: () => void }) {
	const app = useApp();
	const ts = Date.now() / 1000;
	const running = event.start <= ts && event.start + event.duration > ts;
	const past = event.start + event.duration <= ts;
	const { meta } = useMeta(app.metaInEpg ? { title: event.title, subtitle: event.subtitle, eventId: event.id, channelId: event.channelId } : null, 0);

	const timer = async (type: 'record' | 'zap') => {
		try {
			await app.api.addTimer({
				type,
				channelId: event.channelId,
				eventId: event.id,
				start: type === 'record' ? event.start - 120 : event.start - 30,
				end: event.start + event.duration + (type === 'record' ? 600 : 0),
				title: event.title,
				repeat: 'once',
			});
			app.toast(type === 'record' ? t('Aufnahme von „{title}“ geplant', { title: event.title }) : t('Erinnerung an „{title}“ gesetzt', { title: event.title }), 'ok');
			onClose();
		} catch (e: any) {
			app.toast(e.message, 'error');
		}
	};

	return (
		<Dialog
			wide
			help="guide/details"
			onClose={onClose}
			// RECORD: this programme (the global key would record the live channel)
			onAction={(e) => (e.action === 'record' && !past && app.has('timers') ? (timer('record'), true) : false)}
			footer={
				<>
					{running && (
						<Button
							id="ev-watch"
							icon={Play}
							variant="primary"
							autoFocus
							onOk={() => {
								onClose();
								app.zap(channel ?? event.channelId).then(() => app.toTv());
							}}
						>
							{t('Umschalten')}
						</Button>
					)}
					{!past && app.has('timers') && (
						<Button id="ev-rec" icon={CircleDot} variant={running ? 'secondary' : 'primary'} autoFocus={!running} onOk={() => timer('record')}>
							{running ? t('Ab jetzt aufnehmen') : t('Aufnehmen')}
						</Button>
					)}
					{!past && !running && app.has('timers') && (
						<Button id="ev-zap" icon={AlarmClock} onOk={() => timer('zap')}>
							{t('Erinnern')}
						</Button>
					)}
					<Button id="ev-close" variant="ghost" autoFocus={past} onOk={onClose}>
						{t('Schließen')}
					</Button>
				</>
			}
		>
			<div className={`evd ${meta ? 'evd--meta' : ''}`}>
				<div className="evd__hero">
					{meta && <MetaImage className="evd__backdrop" src={meta.backdrop} />}
					{meta && <div className="evd__shade" />}
					{meta?.poster ? <MetaImage className="evd__poster" src={meta.poster} /> : channel && <ChannelLogo channel={channel} size="lg" />}
					<div className="evd__heading">
						<span className="evd__when muted">
							{running && <Badge kind="live">{t('Jetzt')}</Badge>}
							<span className="num">
								{dayLabel(event.start)} · {hhmm(event.start)} – {hhmm(event.start + event.duration)}
							</span>
							<span className="dim">· {minutes(event.duration)}</span>
							{channel && <span className="dim">· {channel.name}</span>}
						</span>
						<h2 className="evd__title">{event.title}</h2>
						{(event.subtitle || meta?.episode?.title) && <span className="evd__subtitle muted">{event.subtitle || meta?.episode?.title}</span>}
						{meta && <MetaFacts meta={meta} />}
					</div>
				</div>
				{running && <Progress value={progress(event.start, event.duration, ts)} />}
				{(event.genre || event.rating) && (
					<div className="evd__meta">
						{event.genre && <Badge>{event.genre}</Badge>}
						{event.rating ? <Badge kind="warn">{t('ab {n}', { n: event.rating })}</Badge> : null}
					</div>
				)}
				<p className="evd__desc">{event.description || meta?.episode?.overview || meta?.overview || t('Keine Beschreibung vorhanden.')}</p>
				{meta && <MetaCast meta={meta} />}
				{meta && <ProviderMark meta={meta} />}
			</div>
		</Dialog>
	);
}
