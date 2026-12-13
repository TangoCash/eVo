/* The theme (module theme, styles/themes.css): html[data-theme], and its
 * size modifiers as --fs-text / --fs-titles (styles/tokens.css). Kept in
 * localStorage too, so the next start paints in it at once instead of the
 * default until evod answers. */
const KEY = 'evo.theme';
export const DEFAULT_THEME = 'evo';

export interface ThemeLook {
	theme: string;
	/** percent of the theme's own sizes: small steps (text) and large (titles) */
	text?: number;
	titles?: number;
}

function paint(t: ThemeLook) {
	const root = document.documentElement;
	if (!t.theme || t.theme === DEFAULT_THEME) delete root.dataset.theme;
	else root.dataset.theme = t.theme;
	const set = (name: string, pct?: number) => {
		if (pct && pct !== 100) root.style.setProperty(name, String(pct / 100));
		else root.style.removeProperty(name);
	};
	set('--fs-text', t.text);
	set('--fs-titles', t.titles);
}

export function applyTheme(t: ThemeLook) {
	paint(t);
	try {
		if (t.theme === DEFAULT_THEME && (t.text ?? 100) === 100 && (t.titles ?? 100) === 100) localStorage.removeItem(KEY);
		else localStorage.setItem(KEY, JSON.stringify(t));
	} catch {
		/* no storage: only this session */
	}
}

/** the theme of the last run, before evod answers */
export function applyStoredTheme() {
	try {
		const v = localStorage.getItem(KEY);
		if (!v) return;
		// before modifiers the value was the bare id
		paint(v.startsWith('{') ? (JSON.parse(v) as ThemeLook) : { theme: v });
	} catch {
		/* none */
	}
}
