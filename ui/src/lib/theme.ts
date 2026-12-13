/* The colour theme (module theme, styles/themes.css): html[data-theme].
 * Kept in localStorage too, so the next start paints in it at once
 * instead of the default until evod answers. */
const KEY = 'evo.theme';
export const DEFAULT_THEME = 'evo';

export function applyTheme(id: string) {
	const root = document.documentElement;
	if (!id || id === DEFAULT_THEME) delete root.dataset.theme;
	else root.dataset.theme = id;
	try {
		if (id && id !== DEFAULT_THEME) localStorage.setItem(KEY, id);
		else localStorage.removeItem(KEY);
	} catch {
		/* no storage: only this session */
	}
}

/** the theme of the last run, before evod answers */
export function applyStoredTheme() {
	try {
		const id = localStorage.getItem(KEY);
		if (id) document.documentElement.dataset.theme = id;
	} catch {
		/* none */
	}
}
