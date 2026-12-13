/* Darstellung: the colour theme (module theme). OK switches at once. */
import { Check } from 'lucide-react';
import type { ThemeSettings } from '../../api/types';
import { useApp } from '../../lib/store';
import { applyTheme } from '../../lib/theme';
import { Row } from '../../components/controls';
import { Group } from '../../components/Nav';
import { SGroup, SectionLoad, useSettings } from './common';

export function AppearanceSettings() {
	const app = useApp();
	const st = useSettings<ThemeSettings, string>(
		() => app.api.themeSettings(),
		(id) => app.api.setTheme(id),
		[app.api],
	);
	const pick = (id: string) => {
		if (!st.data || id === st.data.theme) return;
		applyTheme(id); // at once; the theme event confirms it
		st.set({ ...st.data, theme: id });
		app.api.setTheme(id).then(st.set, (e) => {
			app.toast(`Nicht gespeichert: ${e.message}`, 'error');
			st.reload();
		});
	};
	return (
		<Group id="set-appearance" className="sbody">
			<SectionLoad state={st}>
				{(s) => (
					<SGroup title="Farbschema" note="Gilt sofort, auch für die anderen Bildschirme.">
						{s.themes.map((t, i) => (
							<Row
								key={t.id}
								id={`theme-${t.id}`}
								label={t.title}
								hint={t.hint}
								autoFocus={t.id === s.theme || (i === 0 && !s.themes.some((x) => x.id === s.theme))}
								value={
									<span className="theme-swatch">
										{t.colors.map((c, k) => (
											<span key={k} className="theme-swatch__dot" style={{ background: c }} />
										))}
										<span className={`theme-swatch__check ${t.id === s.theme ? 'theme-swatch__check--on' : ''}`}>
											<Check strokeWidth={2.4} />
										</span>
									</span>
								}
								onOk={() => pick(t.id)}
							/>
						))}
					</SGroup>
				)}
			</SectionLoad>
		</Group>
	);
}
