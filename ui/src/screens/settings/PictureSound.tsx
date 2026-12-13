/* Bild & Ton: video output, picture format, audio and subtitle defaults. */
import { AudioLines, Captions, Languages, Monitor, PictureInPicture2, Proportions, Ratio, Scaling, Tv } from 'lucide-react';
import type { PipPosition, PipSize, SystemSettings } from '../../api/types';
import { useApp } from '../../lib/store';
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
						<SGroup title="Bild">
							<Select
								id="av-res"
								icon={Monitor}
								label="Auflösung"
								hint={`${s.videoMode ? `Jetzt ${s.videoMode} · ` : ''}Automatisch: das Beste bis 1080p, das der Fernseher über HDMI meldet`}
								value={s.resolution}
								options={[
									{ value: 'auto', label: 'Automatisch' },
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
								label="Fernseher"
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
								label="Andere Formate"
								hint="wie Sendungen in einem anderen Format gezeigt werden"
								value={s.aspectMode}
								options={[
									{ value: 'letterbox', label: 'Ganz zeigen (Balken)' },
									{ value: 'panscan', label: 'Pan & Scan' },
									{ value: 'bestfit', label: 'Bestmöglich' },
									{ value: 'fill', label: 'Bild füllen (verzerrt)' },
								]}
								onChange={(aspectMode) => sys.patch({ aspectMode })}
							/>
						</SGroup>

						<SGroup title="Ton">
							<Select
								id="av-digital"
								icon={AudioLines}
								label="Digitalton (HDMI, S/PDIF)"
								hint="Durchreichen: AC3/E-AC3 geht unverändert an den AV-Receiver"
								value={s.audioDigital}
								options={[
									{ value: 'passthrough', label: 'Durchreichen' },
									{ value: 'pcm', label: 'PCM (Stereo)' },
								]}
								onChange={(audioDigital) => sys.patch({ audioDigital })}
							/>
							<Select id="av-alang" icon={Languages} label="Bevorzugte Tonspur" value={s.audioLanguage} options={AUDIO_LANGS} onChange={(audioLanguage) => sys.patch({ audioLanguage })} />
							<Select id="av-sub" icon={Captions} label="Untertitel" value={s.subtitleLanguage} options={[{ value: 'off', label: 'Aus' }, ...AUDIO_LANGS.filter((l) => l.value !== 'orig')]} onChange={(subtitleLanguage) => sys.patch({ subtitleLanguage })} />
						</SGroup>

						{app.has('pip') && app.pip && (
							<SGroup title="Bild im Bild" note="Ein- und ausschalten mit der PIP-Taste (⏮), tauschen mit ⏭; in der Senderliste nimmt ⏮ den gewählten Sender.">
								<Select<PipPosition>
									id="av-pip-pos"
									icon={PictureInPicture2}
									label="Position"
									value={app.pip.position}
									options={[
										{ value: 'top-left', label: 'Oben links' },
										{ value: 'top-right', label: 'Oben rechts' },
										{ value: 'bottom-left', label: 'Unten links' },
										{ value: 'bottom-right', label: 'Unten rechts' },
									]}
									onChange={(position) => app.api.setPip({ position }).catch((e) => app.toast(e.message, 'error'))}
								/>
								<Select<PipSize>
									id="av-pip-size"
									icon={Scaling}
									label="Größe"
									value={app.pip.size}
									options={[
										{ value: 'small', label: 'Klein' },
										{ value: 'medium', label: 'Mittel' },
										{ value: 'large', label: 'Groß' },
									]}
									onChange={(size) => app.api.setPip({ size }).catch((e) => app.toast(e.message, 'error'))}
								/>
							</SGroup>
						)}

						<SGroup title="Fernseher">
							<Toggle id="av-cec" icon={Tv} label="HDMI-CEC" hint="Fernseher mit dem Receiver ein- und ausschalten, Lautstärke über den Fernseher" value={s.hdmiCec} onChange={(hdmiCec) => sys.patch({ hdmiCec })} />
						</SGroup>
					</>
				)}
			</SectionLoad>
		</Group>
	);
}
