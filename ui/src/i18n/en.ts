/* English texts, keyed by the German text of the code (lib/i18n.ts).
 * Keep the keys exactly as in the code, placeholders ({n}) included. One
 * file per part of the interface (en/*.ts). */
import live from './en/live';
import screens from './en/screens';
import settings1 from './en/settings1';
import settings2 from './en/settings2';
import common from './en/common';
import webif from './en/webif';

const own: Record<string, string> = {
	// help overlay
	'Hilfe': 'Help',
	'Tasten': 'Keys',
	'Schließen': 'Close',
	'Hilfe ist nicht verfügbar': 'Help is not available',
	'Keine Hilfe für diese Stelle': 'No help for this place',
	'EXIT halten': 'hold EXIT',
	'Bildformat': 'FORMAT',
	'TV halten': 'hold TV',
	'Siehe auch': 'See also',
	// evod's own list names (lib/bouquets.ts bouquetName)
	'Alle Radiosender': 'All radio channels',
	'Alle IPTV-Sender': 'All IPTV channels',
	// theme hints from the theme module
	'Anthrazit und Eisblau': 'Anthracite and ice blue',
	'Warmes Dunkel, Bernstein und Koralle': 'Warm dark, amber and coral',
	'Tiefes Petrol, Mint und Himmelblau': 'Deep petrol, mint and sky blue',
	'Schwarz und Systemblau, App-Kacheln wie auf dem Apple TV': 'Black and system blue, app tiles as on the Apple TV',
	'Grün auf Schwarz, eigenes Layout und Schrift': 'Green on black, its own layout and font',
	'Messing, Kupfer und Leder, gravierte Schrift und Zahnräder': 'Brass, copper and leather, engraved lettering and gears',
	'Wie das Neutrino der Box: Schwarz, Grau und Orange, Menüfenster und Infobar': 'Like the neutrino of the box: black, grey and orange, menu windows and infobar',
};

const en: Record<string, string> = { ...common, ...live, ...screens, ...settings1, ...settings2, ...webif, ...own };

export default en;
