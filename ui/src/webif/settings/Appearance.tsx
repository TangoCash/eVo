/* Darstellung (screens/settings/Appearance.tsx): the colour theme and the
 * sizes of text and titles (module theme). */
import { useEffect } from 'react';
import type { ThemeChange, ThemeSettings } from '../../api/types';
import { t } from '../../lib/i18n';
import { Card, Loading, RangeField, useLoad, type SP } from './common';

export function AppearanceSection({ api, notify, fail }: SP) {
	const ts = useLoad<ThemeSettings>(() => api.themeSettings(), [api]);
	// changed on the TV or elsewhere
	useEffect(() => api.subscribe((e) => e.type === 'theme' && ts.reload()), [api]); // eslint-disable-line react-hooks/exhaustive-deps
	const s = ts.data;
	if (!s) return <Loading data={s} />;
	const change = (c: ThemeChange, done?: string) =>
		api.setTheme(c).then((n) => {
			ts.set(n);
			if (done) notify(done);
		}, fail);
	const { min, max, step } = s.limits;
	return (
		<>
			<Card title={t('Farbschema')} wide>
				<div className="wi-themes">
					{s.themes.map((th) => (
						<button key={th.id} className={'wi-theme' + (th.id === s.theme ? ' on' : '')} title={t(th.hint)} onClick={() => th.id !== s.theme && change({ theme: th.id }, t('Farbschema: {name}', { name: th.title }))}>
							<span className="wi-theme__sw">
								{th.colors.map((c) => (
									<i key={c} style={{ background: c }} />
								))}
							</span>
							{th.title}
						</button>
					))}
				</div>
			</Card>
			<Card title={t('Schriftgröße')} note={t('gilt für das gewählte Farbschema')}>
				<RangeField label="Text" value={s.text} min={min} max={max} step={step} unit=" %" onChange={(text) => change({ text })} />
				<RangeField label={t('Überschriften')} value={s.titles} min={min} max={max} step={step} unit=" %" onChange={(titles) => change({ titles })} />
			</Card>
		</>
	);
}
