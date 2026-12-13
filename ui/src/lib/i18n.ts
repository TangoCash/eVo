/* The interface's language (system setting "language": de, the default,
 * or en). Texts are written in German in the code and translated where
 * they are shown: t('Sender suchen') looks the German text up in the
 * language's dictionary (i18n/<lang>.ts) and falls back to it, so a text
 * missing there stays readable. Placeholders: t('noch {n} Min.', { n }).
 *
 * t() must run while rendering (or when a toast is made), never at module
 * level: constants stay German and are translated where they are shown.
 * The language is kept in localStorage too, so the next start paints in it
 * at once; a change remounts the screens (App.tsx), nothing reloads. */
import en from '../i18n/en';

export type Lang = 'de' | 'en';
export const LANGS: { value: Lang; label: string }[] = [
	{ value: 'de', label: 'Deutsch' },
	{ value: 'en', label: 'English' },
];
const KEY = 'evo.lang';
const DICTS: Record<Lang, Record<string, string> | null> = { de: null, en };

function stored(): Lang {
	try {
		const v = localStorage.getItem(KEY);
		return v === 'en' ? 'en' : 'de';
	} catch {
		return 'de';
	}
}

let lang: Lang = stored();
document.documentElement.lang = lang;

export function getLang(): Lang {
	return lang;
}

/** the locale for Intl / toLocale* */
export function locale(): string {
	return lang === 'en' ? 'en-GB' : 'de-DE';
}

/** returns true when it changed */
export function setLang(l: string | undefined): boolean {
	const next: Lang = l === 'en' ? 'en' : 'de';
	if (next === lang) return false;
	lang = next;
	document.documentElement.lang = lang;
	try {
		if (lang === 'de') localStorage.removeItem(KEY);
		else localStorage.setItem(KEY, lang);
	} catch {
		/* no storage */
	}
	return true;
}

export function t(text: string, vars?: Record<string, string | number>): string {
	const d = DICTS[lang];
	let s = (d && d[text]) || text;
	if (vars) s = s.replace(/\{(\w+)\}/g, (m, k: string) => (k in vars ? String(vars[k]) : m));
	return s;
}
