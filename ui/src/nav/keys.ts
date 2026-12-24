/* Keyboard → actions: the desktop keyboard (key values, second column
 * below) and TV browsers that send CEA-2014 key codes. The box's remote
 * comes raw from evo-browser and is mapped in remote.ts.
 */

export type Action =
	| 'up'
	| 'down'
	| 'left'
	| 'right'
	| 'ok'
	| 'back'
	| 'exit'
	| 'menu'
	| 'chUp'
	| 'chDown'
	| 'volUp'
	| 'volDown'
	| 'mute'
	| 'red'
	| 'green'
	| 'yellow'
	| 'blue'
	| 'guide'
	| 'info'
	| 'tv'
	| 'av'
	| 'radio'
	| 'audio'
	| 'recordings'
	| 'timers'
	| 'aspect'
	| 'toStart'
	| 'nextFile'
	| 'fav'
	| 'playPause'
	| 'stop'
	| 'rewind'
	| 'forward'
	| 'record'
	| 'pip'
	| 'pipSwap'
	| 'power'
	| 'sleep'
	| 'help'
	| 'text'
	| 'digit';

export interface ActionEvent {
	action: Action;
	digit?: number;
	repeat: boolean;
}

const byKey: Record<string, Action> = {
	ArrowUp: 'up',
	ArrowDown: 'down',
	ArrowLeft: 'left',
	ArrowRight: 'right',
	Enter: 'ok',
	BrowserBack: 'back',
	GoBack: 'back',
	Backspace: 'back',
	Escape: 'exit',
	Exit: 'exit',
	ContextMenu: 'menu',
	Menu: 'menu',
	m: 'menu',
	ChannelUp: 'chUp',
	ChannelDown: 'chDown',
	PageUp: 'chUp',
	PageDown: 'chDown',
	AudioVolumeUp: 'volUp',
	AudioVolumeDown: 'volDown',
	AudioVolumeMute: 'mute',
	'+': 'volUp',
	'-': 'volDown',
	ColorF0Red: 'red',
	ColorF1Green: 'green',
	ColorF2Yellow: 'yellow',
	ColorF3Blue: 'blue',
	F1: 'red',
	F2: 'green',
	F3: 'yellow',
	F4: 'blue',
	Guide: 'guide',
	g: 'guide',
	Info: 'info',
	i: 'info',
	TV: 'tv',
	t: 'tv',
	a: 'av',
	Radio: 'radio',
	r: 'radio',
	Favorites: 'fav',
	BrowserFavorites: 'fav',
	f: 'fav',
	p: 'pip',
	w: 'pipSwap',
	MediaPlayPause: 'playPause',
	MediaPlay: 'playPause',
	MediaPause: 'playPause',
	' ': 'playPause',
	MediaStop: 'stop',
	MediaRewind: 'rewind',
	MediaFastForward: 'forward',
	MediaRecord: 'record',
	MediaTrackPrevious: 'toStart',
	MediaTrackNext: 'nextFile',
	Power: 'power',
	Standby: 'power',
	Help: 'help',
	h: 'help',
};

/* HbbTV / CE-HTML browsers (openhbbtvbrowser, TV browsers) send key codes
   (CEA-2014 VK_*) and no key names */
const byCode: Record<number, Action> = {
	37: 'left',
	38: 'up',
	39: 'right',
	40: 'down',
	13: 'ok',
	461: 'back',
	8: 'back',
	27: 'exit',
	462: 'menu',
	403: 'red',
	404: 'green',
	405: 'yellow',
	406: 'blue',
	427: 'chUp',
	428: 'chDown',
	33: 'chUp',
	34: 'chDown',
	447: 'volUp',
	448: 'volDown',
	449: 'mute',
	457: 'info',
	458: 'guide',
	415: 'playPause',
	19: 'playPause',
	413: 'stop',
	412: 'rewind',
	417: 'forward',
	416: 'record',
};

export function toAction(e: KeyboardEvent): ActionEvent | null {
	// typing into a text field: only the keys that leave it are actions
	const t = e.target as HTMLElement | null;
	const typing = !!t && t.tagName === 'INPUT';
	if (typing && !['ArrowUp', 'ArrowDown', 'Enter', 'Escape', 'BrowserBack', 'GoBack'].includes(e.key))
		return null;
	if (e.key >= '0' && e.key <= '9' && e.key.length === 1 && !typing)
		return { action: 'digit', digit: e.key.charCodeAt(0) - 48, repeat: e.repeat };
	let action: Action | undefined = byKey[e.key];
	if (!action && (!e.key || e.key === 'Unidentified')) {
		if (e.keyCode >= 48 && e.keyCode <= 57 && !typing) return { action: 'digit', digit: e.keyCode - 48, repeat: e.repeat };
		action = byCode[e.keyCode];
	}
	if (!action) return null;
	if (typing && action === 'back' && e.key === 'Backspace') return null;
	return { action, repeat: e.repeat };
}
