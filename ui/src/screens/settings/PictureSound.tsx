/* Bild & Ton: video output, picture format, audio and subtitle defaults. */
import { AudioLines, Captions, Languages, Monitor, MonitorOff, MonitorUp, PictureInPicture2, Power, Proportions, Ratio, Scaling, Tv, Volume2 } from 'lucide-react';
import type { CecSettings, PipPosition, PipSize, SystemSettings } from '../../api/types';
import { useApp } from '../../lib/store';
import { t } from '../../lib/i18n';
import { Select, Toggle } from '../../components/controls';
import { Group } from '../../components/Nav';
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
								hint={s.videoMode ? t('Jetzt {mode} · Automatisch: das Beste bis 1080p, das der Fernseher über HDMI meldet', { mode: s.videoMode }) : t('Automatisch: das Beste bis 1080p, das der Fernseher über HDMI meldet')}
								value={s.resolution}
								options={[
									{ value: 'auto', label: t('Automatisch') },
									{ value: '720p50', label: '720p 50 Hz' },
									{ value: '1080i50', label: '1080i 50 Hz' },
									{ value: '1080p50', label: '1080p 50 Hz' },
									{ value: '2160p50', label: '2160p 50 Hz (UHD)' },
								]}
								onChange={(resolution) => sys.patch({ resolution })}
								autoFocus
							/>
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
						</SGroup>

						<SGroup title={t('Ton')}>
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
							<Select id="av-alang" icon={Languages} label={t('Bevorzugte Tonspur')} value={s.audioLanguage} options={AUDIO_LANGS.map((o) => ({ ...o, label: t(o.label) }))} onChange={(audioLanguage) => sys.patch({ audioLanguage })} />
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
