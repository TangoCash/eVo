/* IPTV: M3U/M3U8 playlists (address or file on the box), their channels
 * with group-title / tvg-id / tvg-logo, and the XMLTV source for each.
 * Red deletes, green reloads, yellow edits, blue searches the channels. */
import { useEffect, useMemo, useRef, useState } from 'react';
import { AlertTriangle, CalendarClock, FileText, Globe, ListVideo, Loader2, Plus, Search, Trash2, Tv } from 'lucide-react';
import type { Channel, Playlist, PlaylistInput } from '../api/types';
import { useApp } from '../lib/store';
import { useActions } from '../nav/NavProvider';
import { focusById } from '../nav/spatial';
import { Group, Layer, Nav } from '../components/Nav';
import { PageHeader } from '../components/PageHeader';
import { VirtualList } from '../components/VirtualList';
import { Badge, ChannelLogo, ColorKeys, Empty, ErrorState, Spinner } from '../components/display';
import { Confirm, Dialog } from '../components/Dialog';
import { Button, Select, TextField } from '../components/controls';
import { Keyboard } from '../components/Keyboard';
import { useAsync } from '../lib/hooks';
import { dayLabel, hhmm } from '../lib/format';
import { t } from '../lib/i18n';
import './IPTVManager.css';

const UPDATE: Record<Playlist['autoUpdate'], string> = { off: 'Nie', start: 'Beim Start', daily: 'Täglich' };

export function IPTVManager() {
	const app = useApp();
	const { api } = app;
	const lists = useAsync(() => api.playlists(), [api]);
	const [sel, setSel] = useState<string | null>(null);
	const [editing, setEditing] = useState<Playlist | 'new' | null>(null);
	const [deleting, setDeleting] = useState<Playlist | null>(null);

	// one subscription (an EventSource each with evod); the latest list via ref
	const latest = useRef(lists);
	latest.current = lists;
	useEffect(
		() =>
			api.subscribe((e) => {
				if (e.type !== 'playlist') return;
				const l = latest.current;
				// a finished import changes counts and groups: read the list again
				if (e.playlist.status !== 'updating') l.reload();
				else l.set((l.data ?? []).map((p) => (p.id === e.playlist.id ? e.playlist : p)));
			}),
		[api],
	);

	const playlists = lists.data ?? [];
	const current = playlists.find((p) => p.id === sel) ?? playlists[0];

	const refresh = async (p: Playlist) => {
		try {
			const r = await api.refreshPlaylist(p.id);
			lists.set(playlists.map((x) => (x.id === p.id ? r : x)));
			app.toast(t('„{name}“ wird neu geladen', { name: p.name }));
		} catch (e: any) {
			app.toast(e.message, 'error');
		}
	};

	const remove = async () => {
		const p = deleting!;
		setDeleting(null);
		try {
			await api.deletePlaylist(p.id);
			lists.set(playlists.filter((x) => x.id !== p.id));
			setSel(null);
			app.toast(t('„{title}“ gelöscht', { title: p.name }), 'ok');
		} catch (e: any) {
			app.toast(e.message, 'error');
		}
	};

	useActions((e) => {
		if (editing || deleting) return;
		if (e.action === 'back') {
			app.back();
			return true;
		}
	});

	return (
		<Layer priority={5} className="page iptv" help="iptv">
			<PageHeader
				icon={ListVideo}
				title="IPTV"
				extra={
					<span className="dim num">
						{playlists.length === 1 ? t('1 Playlist') : t('{n} Playlists', { n: playlists.length })} · {((c) => (c === 1 ? t('1 Sender') : t('{n} Sender', { n: c })))(playlists.reduce((n, p) => n + p.channelCount, 0))}
					</span>
				}
			/>

			{lists.error ? (
				<ErrorState error={lists.error} onRetry={lists.reload} />
			) : !lists.data ? (
				<Spinner />
			) : (
				<div className="iptv__split">
					<Group id="iptv-lists" className="iptv__lists" scroll>
						{playlists.map((p, i) => (
							<Nav
								key={p.id}
								id={`pl-${p.id}`}
								className={`plcard ${current?.id === p.id ? 'plcard--sel' : ''}`}
								autoFocus={i === 0}
								onFocus={() => setSel(p.id)}
								onOk={() => focusById('iptv-channels')}
								onAction={(e) => {
									if (e.action === 'red') return setDeleting(p), true;
									if (e.action === 'green') return refresh(p), true;
									if (e.action === 'yellow') return setEditing(p), true;
									if (e.action === 'right') return focusById('iptv-channels') || undefined;
								}}
							>
								<span className="plcard__head">
									{p.kind === 'url' ? <Globe /> : <FileText />}
									<span className="plcard__name clip">{p.name}</span>
									<PlaylistStatus p={p} />
								</span>
								<span className="plcard__loc clip dim">{p.location}</span>
								<span className="plcard__facts num">
									<span>
										<Tv /> {p.channelCount}
									</span>
									<span>
										<CalendarClock /> {p.epgUrl ? 'XMLTV' : t('kein EPG')}
									</span>
									<span className="dim">{p.updated ? `${dayLabel(p.updated)} ${hhmm(p.updated)}` : t('nie geladen')}</span>
								</span>
								{p.status === 'error' && p.error && <span className="plcard__error clip">{p.error}</span>}
							</Nav>
						))}
						<Button id="pl-add" icon={Plus} variant="primary" className="iptv__add" autoFocus={!playlists.length} onOk={() => setEditing('new')}>
							{t('Playlist hinzufügen')}
						</Button>
					</Group>

					{current ? (
						<PlaylistChannels key={current.id} playlist={current} />
					) : (
						<Empty icon={ListVideo} title={t('Noch keine Playlist')} text={t('Eine M3U- oder M3U8-Adresse (http/https) oder eine Datei auf der Box hinzufügen. Sender, Gruppen, Logos und die XMLTV-Adresse werden übernommen.')} />
					)}
				</div>
			)}

			<ColorKeys className="iptv__keys" red={t('Löschen')} green={t('Neu laden')} yellow={t('Bearbeiten')} blue={t('Suchen')} />

			{editing && (
				<PlaylistEditor
					playlist={editing === 'new' ? null : editing}
					onClose={() => setEditing(null)}
					onSaved={(p) => {
						setEditing(null);
						const exists = playlists.some((x) => x.id === p.id);
						lists.set(exists ? playlists.map((x) => (x.id === p.id ? p : x)) : [...playlists, p]);
						setSel(p.id);
						requestAnimationFrame(() => focusById(`pl-${p.id}`));
					}}
					onDelete={(p) => {
						setEditing(null);
						setDeleting(p);
					}}
				/>
			)}
			{deleting && (
				<Confirm
					title={t('„{title}“ löschen?', { title: deleting.name })}
					text={t('Die Playlist und ihre {n} Sender verschwinden aus allen Listen. Die Quelle selbst bleibt unberührt.', { n: deleting.channelCount })}
					confirm={t('Löschen')}
					danger
					onCancel={() => setDeleting(null)}
					onConfirm={remove}
				/>
			)}
		</Layer>
	);
}

function PlaylistStatus({ p }: { p: Playlist }) {
	if (p.status === 'updating')
		return (
			<Badge kind="accent">
				<Loader2 className="spin" /> {t('Lädt')}
			</Badge>
		);
	if (p.status === 'error')
		return (
			<Badge kind="error">
				<AlertTriangle /> {t('Fehler')}
			</Badge>
		);
	return null;
}

function PlaylistChannels({ playlist }: { playlist: Playlist }) {
	const app = useApp();
	const chans = useAsync(() => app.api.playlistChannels(playlist.id), [app.api, playlist.id, playlist.updated]);
	const [group, setGroup] = useState<string>('');
	const [query, setQuery] = useState('');
	const [searching, setSearching] = useState(false);
	const [index, setIndex] = useState(0);

	const groups = useMemo(() => {
		const g = new Map<string, number>();
		for (const c of chans.data ?? []) g.set(c.group ?? 'Ohne Gruppe', (g.get(c.group ?? 'Ohne Gruppe') ?? 0) + 1);
		return [...g.entries()];
	}, [chans.data]);

	const items = useMemo(() => {
		const q = query.trim().toLowerCase();
		return (chans.data ?? []).filter((c) => (!group || (c.group ?? 'Ohne Gruppe') === group) && (!q || c.name.toLowerCase().includes(q) || c.tvgId?.toLowerCase().includes(q)));
	}, [chans.data, group, query]);

	useActions((e) => {
		if (searching) return;
		if (e.action === 'blue') {
			setSearching(true);
			return true;
		}
	});

	const play = (c: Channel) => app.zap(c).then(() => app.toTv());

	return (
		<section className="iptv__chans">
			<Group id="iptv-groups" className="iptv__groups">
				<Nav id="grp-all" className={`chip ${!group ? 'chip--on' : ''}`} onOk={() => setGroup('')}>
					{t('Alle')} <span className="num dim">{chans.data?.length ?? ''}</span>
				</Nav>
				{groups.map(([g, n]) => (
					<Nav key={g} id={`grp-${g}`} className={`chip ${group === g ? 'chip--on' : ''}`} onOk={() => setGroup(g)}>
						{g === 'Ohne Gruppe' ? t('Ohne Gruppe') : g} <span className="num dim">{n}</span>
					</Nav>
				))}
				{query && (
					<Nav id="grp-query" className="chip chip--on" onOk={() => setQuery('')}>
						<Search /> „{query}“ ✕
					</Nav>
				)}
			</Group>

			{chans.error ? (
				<ErrorState error={chans.error} onRetry={chans.reload} />
			) : !chans.data ? (
				<Spinner />
			) : !items.length ? (
				<Empty icon={Tv} title={chans.data.length ? t('Keine Treffer') : playlist.status === 'error' ? t('Playlist nicht lesbar') : t('Keine Sender')} text={playlist.status === 'error' ? playlist.error : undefined} />
			) : (
				<VirtualList
					id="iptv-channels"
					items={items}
					index={Math.min(index, items.length - 1)}
					onIndex={setIndex}
					rowHeight={4.25}
					onOk={play}
					renderRow={(c, _i, sel) => (
						<div className={`ichrow ${sel ? 'ichrow--sel' : ''}`}>
							<span className="ichrow__nr num">{c.number}</span>
							<ChannelLogo channel={c} size="sm" />
							<span className="ichrow__text">
								<span className="ichrow__name clip">{c.name}</span>
								<span className="ichrow__meta clip">
									{c.group ?? t('Ohne Gruppe')}
									{c.tvgId ? ` · tvg-id ${c.tvgId}` : ''}
								</span>
							</span>
							{c.tvgId ? <Badge kind="ok">EPG</Badge> : <Badge>{t('ohne EPG')}</Badge>}
						</div>
					)}
				/>
			)}

			{searching && (
				<Keyboard
					title={t('Sender suchen')}
					value={query}
					kind="text"
					onDone={(v) => {
						setSearching(false);
						setQuery(v);
						setIndex(0);
						requestAnimationFrame(() => focusById('iptv-channels'));
					}}
					onCancel={() => setSearching(false)}
				/>
			)}
		</section>
	);
}

function PlaylistEditor({ playlist, onClose, onSaved, onDelete }: { playlist: Playlist | null; onClose: () => void; onSaved: (p: Playlist) => void; onDelete: (p: Playlist) => void }) {
	const { api, toast } = useApp();
	const [v, setV] = useState<PlaylistInput>(
		playlist ? { name: playlist.name, kind: playlist.kind, location: playlist.location, epgUrl: playlist.epgUrl, autoUpdate: playlist.autoUpdate } : { name: '', kind: 'url', location: '', epgUrl: '', autoUpdate: 'daily' },
	);
	const [busy, setBusy] = useState(false);
	const set = (p: Partial<PlaylistInput>) => setV((o) => ({ ...o, ...p }));
	const valid = v.location.trim() !== '' && (v.kind === 'file' ? v.location.startsWith('/') : /^https?:\/\/./.test(v.location));

	const save = async () => {
		if (!valid) return toast(v.kind === 'file' ? t('Der Pfad muss mit / beginnen') : t('Die Adresse muss mit http:// oder https:// beginnen'), 'error');
		setBusy(true);
		const input = { ...v, name: v.name.trim() || nameFrom(v.location), epgUrl: v.epgUrl?.trim() || undefined };
		try {
			onSaved(playlist ? await api.updatePlaylist(playlist.id, input) : await api.addPlaylist(input));
			toast(playlist ? t('Playlist gespeichert') : t('„{name}“ wird importiert', { name: input.name }), 'ok');
		} catch (e: any) {
			toast(e.message, 'error');
			setBusy(false);
		}
	};

	return (
		<Dialog
			title={playlist ? t('Playlist bearbeiten') : t('Playlist hinzufügen')}
			help="iptv/edit"
			onClose={onClose}
			footer={
				<>
					{playlist && (
						<Button id="ple-del" icon={Trash2} variant="danger" onOk={() => onDelete(playlist)}>
							{t('Löschen')}
						</Button>
					)}
					<Button id="ple-cancel" variant="ghost" onOk={onClose}>
						{t('Abbrechen')}
					</Button>
					<Button id="ple-save" variant="primary" disabled={busy || !valid} onOk={save}>
						{playlist ? t('Speichern') : t('Importieren')}
					</Button>
				</>
			}
		>
			<Group id="ple-fields" className="ple">
				<Select
					id="ple-kind"
					label={t('Quelle')}
					icon={v.kind === 'url' ? Globe : FileText}
					value={v.kind}
					options={[
						{ value: 'url', label: t('Adresse (http/https)') },
						{ value: 'file', label: t('Datei auf der Box') },
					]}
					onChange={(kind) => set({ kind })}
					autoFocus={!playlist}
				/>
				<TextField id="ple-loc" label={v.kind === 'url' ? t('M3U-Adresse') : t('Pfad')} value={v.location} kind={v.kind === 'url' ? 'url' : 'text'} placeholder={v.kind === 'url' ? t('https://…/liste.m3u8') : t('/media/hdd/iptv/liste.m3u')} onChange={(location) => set({ location: location.trim() })} autoFocus={!!playlist} />
				<TextField id="ple-name" label={t('Name')} value={v.name} placeholder={v.location ? nameFrom(v.location) : t('aus der Adresse')} onChange={(name) => set({ name })} />
				<TextField id="ple-epg" label={t('XMLTV-Adresse')} hint={t('leer: url-tvg aus der Playlist')} value={v.epgUrl ?? ''} kind="url" placeholder={t('automatisch')} onChange={(epgUrl) => set({ epgUrl: epgUrl.trim() })} />
				<Select id="ple-upd" label={t('Automatisch aktualisieren')} value={v.autoUpdate} options={(Object.keys(UPDATE) as Playlist['autoUpdate'][]).map((k) => ({ value: k, label: t(UPDATE[k]) }))} onChange={(autoUpdate) => set({ autoUpdate })} />
			</Group>
		</Dialog>
	);
}

function nameFrom(loc: string) {
	const last = loc.replace(/[?#].*$/, '').split('/').filter(Boolean).pop() ?? 'Playlist';
	return decodeURIComponent(last).replace(/\.m3u8?$/i, '') || 'Playlist';
}
