/* Darstellung: the theme and its size modifiers (module theme). OK on a
 * theme switches at once; LEFT/RIGHT on a size changes it at once. INFO on
 * a size shows the infobar with what plays now over the picture (the page
 * fades out, the focus stays on the slider: LEFT/RIGHT keep working, UP/DOWN
 * go to the other size), INFO again its TMDB stage, then back to the page. */
import { useEffect, useRef, useState } from 'react';
import { createPortal } from 'react-dom';
import { Check, Heading, Type } from 'lucide-react';
import type { ThemeChange, ThemeSettings } from '../../api/types';
import { useApp } from '../../lib/store';
import { applyTheme } from '../../lib/theme';
import { t } from '../../lib/i18n';
import { Row, Slider } from '../../components/controls';
import { Group } from '../../components/Nav';
import { useElementAction } from '../../nav/NavProvider';
import { focusById } from '../../nav/spatial';
import { ChannelInfo } from '../ChannelInfo';
import { SGroup, SectionLoad, useSettings } from './common';

type Stage = 'off' | 'details' | 'meta';
const SIZE_IDS = ['theme-size-text', 'theme-size-titles'];

export function AppearanceSettings() {
	const app = useApp();
	const st = useSettings<ThemeSettings, ThemeChange>(
		() => app.api.themeSettings(),
		(c) => app.api.setTheme(c),
		[app.api],
	);
	const [stage, setStage] = useState<Stage>('off');

	const pick = (id: string) => {
		if (!st.data || id === st.data.theme) return;
		applyTheme({ theme: id }); // at once; the answer brings the theme's sizes
		st.set({ ...st.data, theme: id });
		app.api.setTheme({ theme: id }).then(
			(v) => {
				st.set(v);
				applyTheme({ theme: v.theme, text: v.text, titles: v.titles });
			},
			(e) => {
				app.toast(t('Nicht gespeichert: {msg}', { msg: e.message }), 'error');
				st.reload();
			},
		);
	};

	// a size: painted at once, saved after a short pause
	const size = (k: 'text' | 'titles', v: number) => {
		if (!st.data) return;
		const next = { ...st.data, [k]: v };
		applyTheme({ theme: next.theme, text: next.text, titles: next.titles });
		st.patch({ [k]: v }, { [k]: v });
	};

	// the page fades out while the preview shows (opacity: the focus stays)
	useEffect(() => {
		const root = document.documentElement;
		root.classList.toggle('theme-previewing', stage !== 'off');
		return () => root.classList.remove('theme-previewing');
	}, [stage]);

	return (
		<Group id="set-appearance" className="sbody">
			<SectionLoad state={st}>
				{(s) => (
					<>
						<SGroup title={t('Farbschema')} note={t('Gilt sofort, auch für die anderen Bildschirme.')}>
							{s.themes.map((th, i) => (
								<Row
									key={th.id}
									id={`theme-${th.id}`}
									label={th.title}
									hint={t(th.hint)}
									autoFocus={th.id === s.theme || (i === 0 && !s.themes.some((x) => x.id === s.theme))}
									value={
										<span className="theme-swatch">
											{th.colors.map((c, k) => (
												<span key={k} className="theme-swatch__dot" style={{ background: c }} />
											))}
											<span className={`theme-swatch__check ${th.id === s.theme ? 'theme-swatch__check--on' : ''}`}>
												<Check strokeWidth={2.4} />
											</span>
										</span>
									}
									onOk={() => pick(th.id)}
								/>
							))}
						</SGroup>
						<SGroup
							title={t('Schriftgrößen · {theme}', { theme: s.themes.find((x) => x.id === s.theme)?.title ?? s.theme })}
							note={t('Gelten für dieses Farbschema. INFO zeigt die Infoleiste mit dem aktuellen Programm, noch einmal INFO die Film- und Serieninfos.')}
						>
							<SizeRows s={s} stage={stage} setStage={setStage} size={size} />
						</SGroup>
						{stage !== 'off' && <SizePreview stage={stage} text={s.text} titles={s.titles} />}
					</>
				)}
			</SectionLoad>
		</Group>
	);
}

/** the two sizes. Their own component: the key listener attaches when the
 *  rows exist (after the settings loaded), not at the section's mount */
function SizeRows({ s, stage, setStage, size }: { s: ThemeSettings; stage: Stage; setStage: (f: (s: Stage) => Stage) => void; size: (k: 'text' | 'titles', v: number) => void }) {
	// INFO steps through the preview; while it shows, BACK/EXIT end it and
	// UP/DOWN only switch between the two sizes
	const keys = useElementAction<HTMLDivElement>((e) => {
		if (e.action === 'info') {
			setStage((v) => (v === 'off' ? 'details' : v === 'details' ? 'meta' : 'off'));
			return true;
		}
		if (stage === 'off') return;
		if (e.action === 'back' || e.action === 'exit') {
			setStage(() => 'off');
			return true;
		}
		if (e.action === 'up' || e.action === 'down') {
			const i = SIZE_IDS.indexOf((document.activeElement as HTMLElement | null)?.dataset.navId ?? '');
			const j = i + (e.action === 'down' ? 1 : -1);
			if (j >= 0 && j < SIZE_IDS.length) focusById(SIZE_IDS[j]);
			return true;
		}
		if (e.action === 'ok') return true;
	});
	return (
		<div ref={keys} data-help={stage !== 'off' ? 'settings/appearance/preview' : undefined}>
			<Slider id={SIZE_IDS[0]} icon={Type} label="Text" value={s.text} min={s.limits.min} max={s.limits.max} step={s.limits.step} unit=" %" onChange={(v) => size('text', v)} />
			<Slider id={SIZE_IDS[1]} icon={Heading} label={t('Überschriften')} value={s.titles} min={s.limits.min} max={s.limits.max} step={s.limits.step} unit=" %" onChange={(v) => size('titles', v)} />
		</div>
	);
}

/** the infobar as on live TV, with what plays now, above the settings page */
function SizePreview({ stage, text, titles }: { stage: Stage; text: number; titles: number }) {
	const app = useApp();
	const ch = app.current?.channel;
	const host = useRef<HTMLElement>(document.body);
	return createPortal(
		<div className="theme-preview">
			<ChannelInfo current={app.current} nowNext={app.nowNext} expanded={stage === 'details'} meta={stage === 'meta'} favorite={!!ch && app.favorites.has(ch.id)} />
			<div className="theme-preview__chip">
				<span className="num">Text {text} %</span>
				<span className="num">{t('Überschriften {n} %', { n: titles })}</span>
				<span className="dim">{t('◀ ▶ ändern · INFO {next} · ZURÜCK Ende', { next: stage === 'details' ? t('Film-Infos') : t('Ende') })}</span>
			</div>
		</div>,
		host.current,
	);
}
