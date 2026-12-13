/* Recordings, timers and the media library (files on the box's media). */
import { useEffect, useMemo, useState } from 'react';
import { AlarmClock, CircleDot, Clapperboard, Disc3, File, Folder, HardDrive, Image, Music, Repeat, Video } from 'lucide-react';
import type { LucideIcon } from 'lucide-react';
import type { MediaEntry, MetaInfo, MetaQuery, Recording, Timer } from '../api/types';
import { MetaCast, MetaFacts, MetaImage, MetaMatchDialog, ProviderMark, useMeta } from '../components/Meta';
import { useApp } from '../lib/store';
import { useActions } from '../nav/NavProvider';
import { Layer } from '../components/Nav';
import { PageHeader } from '../components/PageHeader';
import { VirtualList } from '../components/VirtualList';
import { Badge, ColorKeys, Empty, ErrorState, Progress, Spinner } from '../components/display';
import { Confirm } from '../components/Dialog';
import { bytes, hhmm, minutes, shortDate } from '../lib/format';
import { useAsync } from '../lib/hooks';
import { t } from '../lib/i18n';
import './Recordings.css';

type Tab = 'recordings' | 'timers' | 'media';

const REPEAT: Record<Timer['repeat'], string> = { once: 'einmalig', daily: 'täglich', weekdays: 'Mo–Fr', weekly: 'wöchentlich' };
const MEDIA_ICON: Record<MediaEntry['kind'], LucideIcon> = { dir: Folder, video: Video, audio: Music, image: Image, other: File };

export function Recordings({ tab: initial = 'recordings' }: { tab?: Tab }) {
	const app = useApp();
	const { api } = app;
	// tabs of the modules that run: recordings/timers (recordings), media (media)
	const tabs = (['recordings', 'timers', 'media'] as Tab[]).filter((t) => app.has(t === 'media' ? 'media' : 'recordings'));
	const [tab, setTab] = useState<Tab>(tabs.includes(initial) ? initial : tabs[0] ?? initial);
	const recs = useAsync(() => api.recordings(), [api]);
	const timers = useAsync(() => api.timers(), [api]);
	const info = useAsync(() => api.systemInfo(), [api]);
	const [sort, setSort] = useState<'date' | 'title'>('date');
	const [ri, setRi] = useState(0);
	const [ti, setTi] = useState(0);
	const [deleting, setDeleting] = useState<Recording | Timer | null>(null);

	useEffect(
		() =>
			api.subscribe((e) => {
				if (e.type === 'recordings') recs.reload();
				if (e.type === 'timers') timers.reload();
			}),
		// eslint-disable-next-line react-hooks/exhaustive-deps
		[api],
	);

	const sorted = useMemo(() => {
		const l = [...(recs.data ?? [])];
		if (sort === 'title') l.sort((a, b) => a.title.localeCompare(b.title, 'de'));
		else l.sort((a, b) => b.start - a.start);
		return l;
	}, [recs.data, sort]);

	useActions((e) => {
		if (deleting || matching) return;
		// the Mediathek's BACK goes up a folder first (MediaBrowser); this
		// handler mounts with it and would be asked before it, so it leaves
		// that tab alone — at the top the shell's BACK leaves the screen
		if (e.action === 'back' && tab !== 'media') {
			app.back();
			return true;
		}
		if (tab === 'recordings' && e.action === 'yellow') {
			setSort((s) => (s === 'date' ? 'title' : 'date'));
			return true;
		}
	});

	const disk = info.data?.storage.find((s) => s.path.startsWith('/media'));

	const remove = async () => {
		const d = deleting!;
		setDeleting(null);
		try {
			if ('size' in d) {
				await api.deleteRecording(d.id);
				recs.set((recs.data ?? []).filter((r) => r.id !== d.id));
				app.toast(t('„{title}“ gelöscht', { title: d.title }), 'ok');
			} else {
				await api.deleteTimer(d.id);
				timers.set((timers.data ?? []).filter((t) => t.id !== d.id));
				app.toast(t('Timer gelöscht'), 'ok');
			}
		} catch (e: any) {
			app.toast(e.message, 'error');
		}
	};

	const selRec = tab === 'recordings' ? sorted[Math.min(ri, sorted.length - 1)] : undefined;
	const recQuery: MetaQuery | null = selRec ? { title: selRec.title, subtitle: selRec.subtitle, recordingId: selRec.id, channelId: selRec.channelId } : null;
	const recMeta = useMeta(recQuery);
	const [matching, setMatching] = useState(false);

	const pin = async (m: MetaInfo | null) => {
		setMatching(false);
		if (!recQuery) return;
		try {
			const r = await api.pinMeta({ recordingId: recQuery.recordingId }, m && { provider: m.provider, id: m.id });
			recMeta.replace(m ? r : undefined);
			app.toast(m ? t('„{title}“ zugeordnet: {match}', { title: selRec!.title, match: m.title }) : t('Zuordnung aufgehoben'), 'ok');
		} catch (e: any) {
			app.toast(e.message, 'error');
		}
	};

	return (
		<Layer priority={5} className="page recs" help={tab === 'recordings' ? 'recordings' : `recordings/${tab}`}>
			<PageHeader
				icon={tab === 'media' ? Clapperboard : Disc3}
				title={tab === 'media' ? t('Mediathek') : tab === 'timers' ? t('Timer') : t('Aufnahmen')}
				tabs={[
					{ id: 'recordings' as Tab, label: t('Aufnahmen'), count: recs.data?.length },
					{ id: 'timers' as Tab, label: t('Timer'), count: timers.data?.length },
					{ id: 'media' as Tab, label: t('Mediathek') },
				].filter((t) => tabs.includes(t.id))}
				tab={tab}
				onTab={setTab}
				extra={
					disk && (
						<span className="recs__disk">
							<HardDrive />
							<span className="recs__disk-bar">
								<span style={{ transform: `scaleX(${1 - disk.free / disk.total})` }} />
							</span>
							<span className="num dim">{t('{size} frei', { size: bytes(disk.free) })}</span>
						</span>
					)
				}
			/>

			{tab === 'recordings' &&
				(recs.error ? (
					<ErrorState error={recs.error} onRetry={recs.reload} />
				) : !recs.data ? (
					<Spinner />
				) : !sorted.length ? (
					<Empty icon={Disc3} title={t('Noch keine Aufnahmen')} text={t('Mit der Aufnahmetaste oder im TV-Programm (rot) wird eine Sendung aufgenommen.')} />
				) : (
					<div className="recs__split">
						<VirtualList
							id="recs"
							items={sorted}
							index={Math.min(ri, sorted.length - 1)}
							onIndex={setRi}
							rowHeight={5.5}
							autoFocus
							onOk={(r) =>
								api.playRecording(r.id).then(
									() => app.toTv(),
									(e) => app.toast(e.message, 'error'),
								)
							}
							onAction={(e, r) => {
								if (e.action === 'red' && r) return setDeleting(r), true;
								if (e.action === 'green' && r) return setMatching(true), true;
							}}
							renderRow={(r, _i, sel) => (
								<div className={`rrow ${sel ? 'rrow--sel' : ''}`}>
									<span className="rrow__thumb">
										<Video />
									</span>
									<span className="rrow__text">
										<span className="rrow__title clip">
											{r.title}
											{r.subtitle && <span className="rrow__sub"> · {r.subtitle}</span>}
										</span>
										<span className="rrow__meta num">
											{r.channelName} · {shortDate(r.start)} {hhmm(r.start)} · {minutes(r.duration)}
										</span>
										{r.position > 0 && r.position < r.duration && <Progress value={r.position / r.duration} />}
									</span>
									{r.recording ? <Badge kind="rec">{t('Läuft')}</Badge> : r.position === 0 ? <Badge kind="accent">{t('Neu')}</Badge> : r.position >= r.duration ? <Badge>{t('Gesehen')}</Badge> : null}
								</div>
							)}
						/>
						{selRec && <RecordingDetail rec={selRec} meta={recMeta.meta} />}
					</div>
				))}

			{tab === 'timers' &&
				(timers.error ? (
					<ErrorState error={timers.error} onRetry={timers.reload} />
				) : !timers.data ? (
					<Spinner />
				) : !timers.data.length ? (
					<Empty icon={AlarmClock} title={t('Keine Timer')} text={t('Im TV-Programm plant die rote Taste eine Aufnahme, die grüne eine Erinnerung.')} />
				) : (
					<VirtualList
						id="timers"
						items={timers.data}
						index={Math.min(ti, timers.data.length - 1)}
						onIndex={setTi}
						rowHeight={5}
						autoFocus
						onAction={(e, tm) => {
							if (e.action === 'red' && tm) return setDeleting(tm), true;
						}}
						renderRow={(tm, _i, sel) => (
							<div className={`rrow ${sel ? 'rrow--sel' : ''}`}>
								<span className={`rrow__thumb rrow__thumb--${tm.type}`}>{tm.type === 'record' ? <CircleDot /> : <AlarmClock />}</span>
								<span className="rrow__text">
									<span className="rrow__title clip">{tm.title}</span>
									<span className="rrow__meta num">
										{tm.channelName} · {shortDate(tm.start)} {hhmm(tm.start)} – {hhmm(tm.end)}
									</span>
								</span>
								{tm.repeat !== 'once' && (
									<Badge>
										<Repeat /> {t(REPEAT[tm.repeat])}
									</Badge>
								)}
								{tm.state === 'running' ? <Badge kind="rec">{t('Läuft')}</Badge> : tm.state === 'failed' ? <Badge kind="error">{t('Fehler')}</Badge> : <Badge>{tm.type === 'record' ? t('Aufnahme') : t('Erinnerung')}</Badge>}
							</div>
						)}
					/>
				))}

			{tab === 'media' && <MediaBrowser />}

			<ColorKeys className="recs__keys" red={tab !== 'media' ? t('Löschen') : undefined} green={tab === 'recordings' && selRec ? t('Infos zuordnen') : undefined} yellow={tab === 'recordings' ? (sort === 'date' ? t('Nach Titel') : t('Nach Datum')) : undefined} />

			{matching && recQuery && <MetaMatchDialog query={recQuery} current={recMeta.meta} onPick={pin} onClose={() => setMatching(false)} />}

			{deleting && (
				<Confirm
					title={'size' in deleting ? t('„{title}“ löschen?', { title: deleting.title }) : t('Timer löschen?')}
					text={'size' in deleting ? t('Die Aufnahme ({size}) wird endgültig gelöscht.', { size: bytes(deleting.size) }) : t('{title} am {date} um {time}', { title: deleting.title, date: shortDate(deleting.start), time: hhmm(deleting.start) })}
					confirm={t('Löschen')}
					danger
					onCancel={() => setDeleting(null)}
					onConfirm={remove}
				/>
			)}
		</Layer>
	);
}

function MediaBrowser() {
	const app = useApp();
	const [path, setPath] = useState('');
	const [index, setIndex] = useState(0);
	const dir = useAsync(() => app.api.media(path), [app.api, path]);

	useActions((e) => {
		if (e.action === 'back' && path && dir.data) {
			setPath(dir.data.parent ?? '');
			setIndex(0);
			return true;
		}
	});

	if (dir.error) return <ErrorState error={dir.error} onRetry={dir.reload} />;
	if (!dir.data) return <Spinner />;
	const entries = [...dir.data.entries].sort((a, b) => (a.kind === 'dir') === (b.kind === 'dir') ? a.name.localeCompare(b.name, 'de') : a.kind === 'dir' ? -1 : 1);
	return (
		<div className="media">
			<div className="media__path dim">{path || t('Speicher')}</div>
			{!entries.length ? (
				<Empty icon={Folder} title={t('Dieser Ordner ist leer')} />
			) : (
				<VirtualList
					id={`media-${path}`}
					items={entries}
					index={Math.min(index, entries.length - 1)}
					onIndex={setIndex}
					rowHeight={4}
					autoFocus
					onOk={(m) => {
						if (m.kind === 'dir') {
							setPath(m.path);
							setIndex(0);
						} else if (m.kind === 'video' || m.kind === 'audio') {
							app.api.playFile(m.path).then(
								() => app.toTv(),
								(e) => app.toast(e.message, 'error'),
							);
						} else app.toast(t('Dieser Dateityp wird nicht abgespielt'));
					}}
					renderRow={(m, _i, sel) => {
						const Icon = path === '' ? HardDrive : MEDIA_ICON[m.kind];
						return (
							<div className={`mrow ${sel ? 'mrow--sel' : ''}`}>
								<Icon className={`mrow__icon mrow__icon--${m.kind}`} />
								<span className="mrow__name clip">{m.name}</span>
								{m.size !== undefined && <span className="mrow__size num dim">{bytes(m.size)}</span>}
							</div>
						);
					}}
				/>
			)}
		</div>
	);
}

function RecordingDetail({ rec, meta }: { rec: Recording; meta: MetaInfo | null }) {
	return (
		<aside className={`recs__detail ${meta ? 'recs__detail--meta' : ''}`} key={rec.id}>
			{meta && <MetaImage className="recs__backdrop" src={meta.backdrop} />}
			{meta && <div className="recs__shade" />}
			<div className="recs__detail-head">
				{meta?.poster && <MetaImage className="recs__poster" src={meta.poster} />}
				<div className="recs__detail-title">
					<span className="eyebrow">{rec.channelName}</span>
					<h2>{rec.title}</h2>
					{(rec.subtitle || meta?.episode?.title) && <span className="muted">{rec.subtitle || meta?.episode?.title}</span>}
					{meta && <MetaFacts meta={meta} />}
				</div>
			</div>
			<span className="dim num">
				{shortDate(rec.start)} · {hhmm(rec.start)} · {minutes(rec.duration)} · {bytes(rec.size)}
			</span>
			<p className="muted clip-3">{rec.description || meta?.episode?.overview || meta?.overview || t('Keine Beschreibung.')}</p>
			{rec.position > 0 && rec.position < rec.duration && <span className="dim">{t('Weiter ab {time}', { time: minutes(rec.position) })}</span>}
			{meta && <MetaCast meta={meta} max={4} />}
			{meta && <ProviderMark meta={meta} />}
		</aside>
	);
}
