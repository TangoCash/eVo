/* Bild & Ton (screens/settings/PictureSound.tsx): resolution, sound and
 * subtitle languages, picture in picture, HDMI-CEC and the box's own
 * settings in /proc/stb (module stbproc, "Erweitert"). */
import { useEffect, useState } from 'react';
import type { CecSettings, PipState, StbProcItem, StbProcSettings, SystemSettings } from '../../api/types';
import { t } from '../../lib/i18n';
import { modeLabel, resolutionOptions } from '../../lib/videomode';
import { Card, Loading, Modal, RangeField, SelectField, ToggleField, useLoad, useSettingsObj, type SP } from './common';

const LANGS = [
	{ value: 'deu', label: 'Deutsch' },
	{ value: 'eng', label: 'Englisch' },
	{ value: 'fra', label: 'Französisch' },
	{ value: 'ita', label: 'Italienisch' },
	{ value: 'spa', label: 'Spanisch' },
	{ value: 'tur', label: 'Türkisch' },
	{ value: 'orig', label: 'Originalton' },
];

export function PictureSoundSection(p: SP) {
	const { api, fail, has } = p;
	const sys = useSettingsObj<SystemSettings>(() => api.systemSettings(), (x) => api.setSystemSettings(x), fail, [api]);
	const proc = has('stbproc');
	const [procOpen, setProcOpen] = useState(false);
	// a new resolution waits for a yes (30 s, as on the TV)
	useEffect(
		() =>
			api.subscribe((e) => {
				if (e.type === 'videomode') sys.reload();
			}),
		[api], // eslint-disable-line react-hooks/exhaustive-deps
	);
	const s = sys.data;
	if (!s) return <Loading data={s} />;
	const resolution = (a: 'confirm' | 'revert') => api.resolution(a).then((v) => sys.set(v), fail);
	return (
		<>
			<Card title={t('Bild')}>
				<SelectField
					label={t('Auflösung')}
					hint={s.videoMode ? t('Jetzt {mode}', { mode: modeLabel(s.videoMode) }) : undefined}
					value={s.resolution}
					options={resolutionOptions(s)}
					onChange={(resolution) => sys.patch({ resolution }).then(() => sys.reload())}
				/>
				<ToggleField label={t('Bildrate anpassen')} hint={t('Wiedergabe von Filmen und Streams mit 24 oder 60 Bildern pro Sekunde in ihrer Bildrate, nur in Modi, die der Fernseher meldet')} value={!!s.autoFrameRate} onChange={(autoFrameRate) => sys.patch({ autoFrameRate })} />
				{!!s.resolutionPending && (
					<div className="wi-row wrap">
						<span className="grow">{t('Neue Auflösung behalten? Sonst schaltet die Box zurück.')}</span>
						<button className="primary" onClick={() => resolution('confirm')}>
							{t('Behalten')}
						</button>
						<button onClick={() => resolution('revert')}>{t('Zurück')}</button>
					</div>
				)}
				{!proc && (
					<>
						<SelectField
							label={t('Fernseher')}
							value={s.aspect}
							options={[
								{ value: '16:9', label: '16:9' },
								{ value: '4:3', label: '4:3' },
							]}
							onChange={(aspect) => sys.patch({ aspect })}
						/>
						<SelectField
							label={t('Andere Formate')}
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
			</Card>
			<Card title={t('Ton')}>
				{!proc && (
					<SelectField
						label={t('Digitalton (HDMI, S/PDIF)')}
						value={s.audioDigital}
						options={[
							{ value: 'passthrough', label: t('Durchreichen') },
							{ value: 'pcm', label: 'PCM (Stereo)' },
						]}
						onChange={(audioDigital) => sys.patch({ audioDigital })}
					/>
				)}
				<SelectField label={t('Bevorzugte Tonspur')} value={s.audioLanguage} options={LANGS.map((o) => ({ ...o, label: t(o.label) }))} onChange={(audioLanguage) => sys.patch({ audioLanguage })} />
				<ToggleField label={t('AC3 bevorzugen')} hint={t('wenn ein Sender oder Film in der gewählten Sprache auch AC3 oder E-AC3 (Dolby Digital) hat')} value={!!s.preferAc3} onChange={(preferAc3) => sys.patch({ preferAc3 })} />
				<SelectField label={t('Untertitel')} value={s.subtitleLanguage} options={[{ value: 'off', label: t('Aus') }, ...LANGS.filter((l) => l.value !== 'orig').map((o) => ({ ...o, label: t(o.label) }))]} onChange={(subtitleLanguage) => sys.patch({ subtitleLanguage })} />
			</Card>
			{has('pip') && <PipCard {...p} />}
			{proc && (
				<Card title={t('Erweitert')} note={t('Format, HDMI, Digitalton, Bildverbesserung')}>
					<div className="wi-row">
						<button onClick={() => setProcOpen(true)}>{t('Einstellungen der Box …')}</button>
					</div>
				</Card>
			)}
			{has('cec') && <CecCard {...p} />}
			{procOpen && <StbProcModal {...p} onClose={() => setProcOpen(false)} />}
		</>
	);
}

function PipCard({ api, fail }: SP) {
	const pip = useLoad<PipState>(() => api.pip(), [api]);
	const d = pip.data;
	if (!d) return null;
	const set = (x: { position?: PipState['position']; size?: PipState['size'] }) => api.setPip(x).then((v) => pip.set(v), fail);
	return (
		<Card title={t('Bild im Bild')}>
			<SelectField
				label="Position"
				value={d.position}
				options={[
					{ value: 'top-left', label: t('Oben links') },
					{ value: 'top-right', label: t('Oben rechts') },
					{ value: 'bottom-left', label: t('Unten links') },
					{ value: 'bottom-right', label: t('Unten rechts') },
				]}
				onChange={(position) => set({ position })}
			/>
			<SelectField
				label={t('Größe')}
				value={d.size}
				options={[
					{ value: 'small', label: t('Klein') },
					{ value: 'medium', label: t('Mittel') },
					{ value: 'large', label: t('Groß') },
				]}
				onChange={(size) => set({ size })}
			/>
		</Card>
	);
}

function CecCard({ api, fail }: SP) {
	const cec = useSettingsObj<CecSettings>(() => api.cecSettings(), (x) => api.setCec(x), fail, [api]);
	const c = cec.data;
	if (!c) return null;
	return (
		<Card title={t('Fernseher (HDMI-CEC)')}>
			<ToggleField label="HDMI-CEC" hint={t('Fernseher und Receiver steuern sich gegenseitig über HDMI')} value={c.enabled} onChange={(enabled) => cec.patch({ enabled })} />
			<ToggleField label={t('Fernseher einschalten')} hint={t('Mit dem Receiver an, auf seinen HDMI-Eingang')} value={c.tvOn} disabled={!c.enabled} onChange={(tvOn) => cec.patch({ tvOn })} />
			<ToggleField label={t('Fernseher ausschalten')} hint={t('Mit dem Standby des Receivers, außer er zeigt eine andere Quelle')} value={c.tvOff} disabled={!c.enabled} onChange={(tvOff) => cec.patch({ tvOff })} />
			<ToggleField label={t('Receiver folgt dem Fernseher')} hint={t('Fernseher aus: Standby; auf den Eingang des Receivers oder seine Ein-Taste: an')} value={c.followTv} disabled={!c.enabled} onChange={(followTv) => cec.patch({ followTv })} />
			<SelectField<CecSettings['volume']>
				label={t('Lautstärke')}
				hint={t('Wohin die Lautstärketasten gehen')}
				value={c.volume}
				disabled={!c.enabled}
				options={[
					{ value: 'box', label: t('Receiver') },
					{ value: 'tv', label: t('Fernseher') },
					{ value: 'amp', label: t('AV-Receiver') },
				]}
				onChange={(volume) => cec.patch({ volume })}
			/>
		</Card>
	);
}

const PROC_GROUPS: [StbProcItem['group'], string][] = [
	['video', 'Bildausgabe der Box'],
	['audio', 'Tonausgabe der Box'],
	['enhance', 'Bildverbesserung'],
];

/* the box's settings in /proc/stb, as the TV's "Erweitert" */
function StbProcModal({ api, fail, notify, onClose }: SP & { onClose: () => void }) {
	const st = useLoad<StbProcSettings>(() => api.stbProc(), [api]);
	const d = st.data;
	const send = (c: Record<string, string | number | null> | { reset: true }) => api.setStbProc(c).then((v) => st.set(v), fail);
	const label = (i: StbProcItem, v: string | number) => i.choices?.find((c) => c.value === v)?.label ?? `${v}${i.unit ? ' ' + i.unit : ''}`;
	return (
		<Modal
			title={t('Erweitert')}
			wide
			onClose={onClose}
			footer={
				d?.items.some((i) => i.changed) && (
					<button onClick={() => send({ reset: true }).then(() => notify(t('Box-Einstellungen zurückgesetzt')))}>{t('Box-Einstellungen zurücksetzen')}</button>
				)
			}
		>
			{!d ? (
				<Loading data={d} />
			) : (
				<>
					{PROC_GROUPS.map(([g, title]) => {
						const items = d.items.filter((i) => i.group === g);
						if (!items.length) return null;
						return (
							<div key={g}>
								<h3>{t(title)}</h3>
								{items.map((i) => {
									const hint = i.changed ? t('Standard: {v}', { v: t(label(i, i.default)) }) : undefined;
									return i.kind === 'choice' ? (
										<SelectField key={i.id} label={t(i.label)} hint={hint} value={String(i.value)} options={(i.choices ?? []).map((c) => ({ value: c.value, label: t(c.label) }))} onChange={(v) => send({ [i.id]: v })} />
									) : (
										<RangeField key={i.id} label={t(i.label)} hint={hint} value={Number(i.value)} min={i.min ?? 0} max={i.max ?? 100} step={i.step} unit={i.unit ? ' ' + i.unit : ''} onChange={(v) => send({ [i.id]: v })} />
									);
								})}
							</div>
						);
					})}
					<p className="wi-set__note dim">{t('Beim Start setzt evo Format, Farbraum, Helligkeit, Kontrast, Farbe, Farbton und AC3/DTS wie neutrino; alles andere bleibt, wie die Box es hat, bis es geändert wird.')}</p>
				</>
			)}
		</Modal>
	);
}
