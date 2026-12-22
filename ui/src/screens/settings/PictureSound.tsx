/* Bild & Ton: video output, picture format, audio and subtitle defaults. */
import { AudioLines, AudioWaveform, Captions, Cpu, Film, RotateCcw, SlidersHorizontal, Languages, Monitor, MonitorOff, MonitorUp, PictureInPicture2, Power, Proportions, Ratio, Scaling, Tv, Volume2 } from 'lucide-react';
import type { CecSettings, PipPosition, PipSize, StbProcItem, StbProcSettings, SystemSettings } from '../../api/types';
import { useApp } from '../../lib/store';
import { t } from '../../lib/i18n';
import { modeLabel, resolutionOptions } from '../../lib/videomode';
import { Button, Row, Select, Slider, Toggle } from '../../components/controls';
import { Dialog } from '../../components/Dialog';
import { Group } from '../../components/Nav';
import { useState } from 'react';
import { SGroup, SectionLoad, useSettings } from './common';

const AUDIO_LANGS = [
	{ value: 'deu', label: 'Deutsch' },
	{ value: 'eng', label: 'Englisch' },
	{ value: 'fra', label: 'Französisch' },
	{ value: 'ita', label: 'Italienisch' },
	{ value: 'spa', label: 'Spanisch' },
	{ value: 'tur', label: 'Türkisch' },
	{ value: 'orig', label: 'Originalton' },
];

export function PictureSoundSettings() {
	const app = useApp();
	const sys = useSettings<SystemSettings>(() => app.api.systemSettings(), (p) => app.api.setSystemSettings(p), [app.api]);
	// with the box's own settings (module stbproc) its format and digital sound replace these
	const proc = app.has('stbproc');
	const [procOpen, setProcOpen] = useState(false);

	return (
		<Group id="set-av" className="sbody">
			<SectionLoad state={sys}>
				{(s) => (
					<>
						<SGroup title={t('Bild')}>
							<Select
								id="av-res"
								icon={Monitor}
								label={t('Auflösung')}
								hint={s.videoMode ? t('Jetzt {mode} · Automatisch: das Beste bis 1080p, das der Fernseher über HDMI meldet', { mode: modeLabel(s.videoMode) }) : t('Automatisch: das Beste bis 1080p, das der Fernseher über HDMI meldet')}
								value={s.resolution}
								options={resolutionOptions(s)}
								onChange={(resolution) => sys.patch({ resolution })}
								autoFocus
							/>
							<Toggle id="av-afr" icon={Film} label={t('Bildrate anpassen')} hint={t('Wiedergabe von Filmen und Streams mit 24 oder 60 Bildern pro Sekunde in ihrer Bildrate, nur in Modi, die der Fernseher meldet')} value={!!s.autoFrameRate} onChange={(autoFrameRate) => sys.patch({ autoFrameRate })} />
							{!proc && (
								<>
									<Select
										id="av-aspect"
										icon={Ratio}
										label={t('Fernseher')}
										value={s.aspect}
										options={[
											{ value: '16:9', label: '16:9' },
											{ value: '4:3', label: '4:3' },
										]}
										onChange={(aspect) => sys.patch({ aspect })}
									/>
									<Select
										id="av-mode"
										icon={Proportions}
										label={t('Andere Formate')}
										hint={t('wie Sendungen in einem anderen Format gezeigt werden')}
										value={s.aspectMode}
										options={[
											{ value: 'letterbox', label: t('Ganz zeigen (Balken)') },
											{ value: 'panscan', label: 'Pan & Scan' },
											{ value: 'bestfit', label: t('Bestmöglich') },
											{ value: 'fill', label: t('Bild füllen (verzerrt)') },
										]}
										onChange={(aspectMode) => sys.patch({ aspectMode })}
									/>
								</>
							)}
						</SGroup>

						<SGroup title={t('Ton')}>
							{!proc && (
								<Select
									id="av-digital"
									icon={AudioLines}
									label={t('Digitalton (HDMI, S/PDIF)')}
									hint={t('Durchreichen: AC3/E-AC3 geht unverändert an den AV-Receiver')}
									value={s.audioDigital}
									options={[
										{ value: 'passthrough', label: t('Durchreichen') },
										{ value: 'pcm', label: 'PCM (Stereo)' },
									]}
									onChange={(audioDigital) => sys.patch({ audioDigital })}
								/>
							)}
							<Select id="av-alang" icon={Languages} label={t('Bevorzugte Tonspur')} value={s.audioLanguage} options={AUDIO_LANGS.map((o) => ({ ...o, label: t(o.label) }))} onChange={(audioLanguage) => sys.patch({ audioLanguage })} />
							<Toggle id="av-ac3" icon={AudioWaveform} label={t('AC3 bevorzugen')} hint={t('wenn ein Sender oder Film in der gewählten Sprache auch AC3 oder E-AC3 (Dolby Digital) hat')} value={!!s.preferAc3} onChange={(preferAc3) => sys.patch({ preferAc3 })} />
							<Select id="av-sub" icon={Captions} label={t('Untertitel')} value={s.subtitleLanguage} options={[{ value: 'off', label: t('Aus') }, ...AUDIO_LANGS.filter((l) => l.value !== 'orig').map((o) => ({ ...o, label: t(o.label) }))]} onChange={(subtitleLanguage) => sys.patch({ subtitleLanguage })} />
						</SGroup>

						{app.has('pip') && app.pip && (
							<SGroup title={t('Bild im Bild')} note={t('Ein- und ausschalten mit der PIP-Taste (⏮), tauschen mit ⏭; in der Senderliste nimmt ⏮ den gewählten Sender.')}>
								<Select<PipPosition>
									id="av-pip-pos"
									icon={PictureInPicture2}
									label="Position"
									value={app.pip.position}
									options={[
										{ value: 'top-left', label: t('Oben links') },
										{ value: 'top-right', label: t('Oben rechts') },
										{ value: 'bottom-left', label: t('Unten links') },
										{ value: 'bottom-right', label: t('Unten rechts') },
									]}
									onChange={(position) => app.api.setPip({ position }).catch((e) => app.toast(e.message, 'error'))}
								/>
								<Select<PipSize>
									id="av-pip-size"
									icon={Scaling}
									label={t('Größe')}
									value={app.pip.size}
									options={[
										{ value: 'small', label: t('Klein') },
										{ value: 'medium', label: t('Mittel') },
										{ value: 'large', label: t('Groß') },
									]}
									onChange={(size) => app.api.setPip({ size }).catch((e) => app.toast(e.message, 'error'))}
								/>
							</SGroup>
						)}

						{proc && (
							<SGroup>
								<Row id="av-proc" icon={Cpu} label={t('Erweitert')} hint={t('Format, HDMI, Digitalton, Bildverbesserung')} chevron onOk={() => setProcOpen(true)} />
							</SGroup>
						)}
						{procOpen && <StbProcDialog onClose={() => setProcOpen(false)} />}

						{app.has('cec') && <CecGroup />}
					</>
				)}
			</SectionLoad>
		</Group>
	);
}

/* HDMI-CEC (module cec): the television with the box, and the box with it */
function CecGroup() {
	const app = useApp();
	const cec = useSettings<CecSettings>(() => app.api.cecSettings(), (p) => app.api.setCec(p), [app.api]);
	const c = cec.data;
	if (!c) return null;
	return (
		<SGroup title={t('Fernseher (HDMI-CEC)')}>
			<Toggle id="av-cec" icon={Tv} label="HDMI-CEC" hint={t('Fernseher und Receiver steuern sich gegenseitig über HDMI')} value={c.enabled} onChange={(enabled) => cec.patch({ enabled })} />
			{c.enabled && (
				<>
					<Toggle id="av-cec-on" icon={MonitorUp} label={t('Fernseher einschalten')} hint={t('Mit dem Receiver an, auf seinen HDMI-Eingang')} value={c.tvOn} onChange={(tvOn) => cec.patch({ tvOn })} />
					<Toggle id="av-cec-off" icon={MonitorOff} label={t('Fernseher ausschalten')} hint={t('Mit dem Standby des Receivers, außer er zeigt eine andere Quelle')} value={c.tvOff} onChange={(tvOff) => cec.patch({ tvOff })} />
					<Toggle id="av-cec-follow" icon={Power} label={t('Receiver folgt dem Fernseher')} hint={t('Fernseher aus: Standby; auf den Eingang des Receivers oder seine Ein-Taste: an')} value={c.followTv} onChange={(followTv) => cec.patch({ followTv })} />
					<Select<CecSettings['volume']>
						id="av-cec-volume"
						icon={Volume2}
						label={t('Lautstärke')}
						hint={t('Wohin die Lautstärketasten gehen')}
						value={c.volume}
						options={[
							{ value: 'box', label: t('Receiver') },
							{ value: 'tv', label: t('Fernseher') },
							{ value: 'amp', label: t('AV-Receiver') },
						]}
						onChange={(volume) => cec.patch({ volume })}
					/>
				</>
			)}
		</SGroup>
	);
}

/* the box's picture and sound settings in /proc/stb (module stbproc): only
 * what its driver has; what was never changed stays as the box had it */
const PROC_GROUPS: [StbProcItem['group'], string][] = [
	['video', 'Bildausgabe der Box'],
	['audio', 'Tonausgabe der Box'],
	['enhance', 'Bildverbesserung'],
];

function StbProcDialog({ onClose }: { onClose: () => void }) {
	const app = useApp();
	const st = useSettings<StbProcSettings, Record<string, string | number | null>>(() => app.api.stbProc(), (p) => app.api.setStbProc(p), [app.api]);
	const d = st.data;
	if (!d) return null;
	const set = (id: string, value: string | number) => st.patch({ [id]: value }, { items: d.items.map((i) => (i.id === id ? { ...i, value, changed: true } : i)) });
	const label = (i: StbProcItem, v: string | number) => i.choices?.find((c) => c.value === v)?.label ?? `${v}${i.unit ?? ''}`;
	const changed = d.items.some((i) => i.changed);
	return (
		<Dialog
			wide
			title={t('Erweitert')}
			help="settings/av"
			onClose={onClose}
			footer={
				changed && (
					<Button
						id="av-proc-reset"
						icon={RotateCcw}
						onOk={() =>
							app.api.setStbProc({ reset: true }).then(
								(v) => st.set(v),
								(e) => app.toast(e.message, 'error'),
							)
						}
					>
						{t('Box-Einstellungen zurücksetzen')}
					</Button>
				)
			}
		>
			<Group id="av-proc-rows" className="sdialog" scroll>
				{PROC_GROUPS.map(([g, title], gi) => {
					const items = d.items.filter((i) => i.group === g);
					if (!items.length) return null;
					return (
						<SGroup key={g} title={t(title)}>
							{items.map((i, n) =>
								i.kind === 'choice' ? (
									<Select
										key={i.id}
										id={`av-proc-${i.id}`}
										icon={SlidersHorizontal}
										label={t(i.label)}
										hint={i.changed ? t('Standard: {v}', { v: t(label(i, i.default)) }) : undefined}
										value={String(i.value)}
										options={(i.choices ?? []).map((c) => ({ value: c.value, label: t(c.label) }))}
										onChange={(v) => set(i.id, v)}
										autoFocus={gi === 0 && n === 0}
									/>
								) : (
									<Slider key={i.id} id={`av-proc-${i.id}`} icon={SlidersHorizontal} label={t(i.label)} value={Number(i.value)} min={i.min ?? 0} max={i.max ?? 100} step={i.step} unit={i.unit ? ` ${i.unit}` : ''} onChange={(v) => set(i.id, v)} />
								),
							)}
						</SGroup>
					);
				})}
				<p className="sgroup__note">{t('Beim Start setzt evo Format, Farbraum, Helligkeit, Kontrast, Farbe, Farbton und AC3/DTS wie neutrino; alles andere bleibt, wie die Box es hat, bis es geändert wird.')}</p>
			</Group>
		</Dialog>
	);
}
