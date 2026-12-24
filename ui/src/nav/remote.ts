/* Raw input events from evo-browser → actions.
 *
 * evo-browser grabs the box's input devices and hands every key event on
 * unchanged, as the window event 'evo-key' with
 *   { code: Linux key code, value: 0 release | 1 press | 2 auto-repeat,
 *     device: input device name, age: ms since the kernel saw it }.
 * What a key means is decided here — one table for every remote; codes as
 * neutrino's rcinput and enigma2's keymap.xml see them on STB remotes
 * (linux/input-event-codes.h).
 *
 * - EXIT / BACK: a short press is 'back' (one level up), holding it
 *   'exit' (straight back to TV). The remotes have one such key; the
 *   desktop keyboard has Backspace and Esc for the two.
 * - TV: a short press is 'tv', holding it 'av' (the HDMI input). The AV key
 *   of the Vu+ remotes is for the television, the box gets nothing of it.
 * - Auto-repeat is dropped while the previous action is not on the screen
 *   yet: a box that paints slower than the remote repeats would otherwise
 *   keep moving the focus after the key is let go.
 * - ?keylog in the URL logs key → painted latency to the console (the box
 *   shows it in evo-browser's output).
 */
import type { Action, ActionEvent } from './keys';

const byCode: Record<number, Action> = {
	103: 'up', // KEY_UP
	108: 'down', // KEY_DOWN
	105: 'left', // KEY_LEFT
	106: 'right', // KEY_RIGHT
	352: 'ok', // KEY_OK
	28: 'ok', // KEY_ENTER
	96: 'ok', // KEY_KPENTER
	1: 'exit', // KEY_ESC (keyboard)
	139: 'menu', // KEY_MENU
	357: 'menu', // KEY_OPTION
	402: 'chUp', // KEY_CHANNELUP
	403: 'chDown', // KEY_CHANNELDOWN
	104: 'chUp', // KEY_PAGEUP
	109: 'chDown', // KEY_PAGEDOWN
	115: 'volUp', // KEY_VOLUMEUP
	114: 'volDown', // KEY_VOLUMEDOWN
	78: 'volUp', // KEY_KPPLUS
	74: 'volDown', // KEY_KPMINUS
	113: 'mute', // KEY_MUTE
	398: 'red', // KEY_RED
	399: 'green', // KEY_GREEN
	400: 'yellow', // KEY_YELLOW
	401: 'blue', // KEY_BLUE
	59: 'red', // KEY_F1
	60: 'green', // KEY_F2
	61: 'yellow', // KEY_F3
	62: 'blue', // KEY_F4
	365: 'guide', // KEY_EPG
	362: 'timers', // KEY_PROGRAM: the clock key
	358: 'info', // KEY_INFO
	390: 'av', // KEY_AUX
	385: 'radio', // KEY_RADIO
	364: 'fav', // KEY_FAVORITES
	156: 'fav', // KEY_BOOKMARKS: CONTEXT of the HD51 remote, which has no FAV
	392: 'audio', // KEY_AUDIO
	393: 'recordings', // KEY_VIDEO: the list key with an R of the Vu+ remotes
	366: 'recordings', // KEY_PVR
	144: 'recordings', // KEY_FILE: the list key of the hd6x remotes
	227: 'aspect', // KEY_SWITCHVIDEOMODE
	164: 'playPause', // KEY_PLAYPAUSE
	207: 'playPause', // KEY_PLAY
	119: 'playPause', // KEY_PAUSE
	200: 'playPause', // KEY_PLAYCD
	201: 'playPause', // KEY_PAUSECD
	128: 'stop', // KEY_STOP
	166: 'stop', // KEY_STOPCD
	168: 'rewind', // KEY_REWIND
	208: 'forward', // KEY_FASTFORWARD
	167: 'record', // KEY_RECORD
	165: 'toStart', // KEY_PREVIOUSSONG
	163: 'nextFile', // KEY_NEXTSONG
	// picture in picture: neutrino's key_pip_close / key_pip_swap defaults
	412: 'pip', // KEY_PREVIOUS
	407: 'pipSwap', // KEY_NEXT
	138: 'help', // KEY_HELP
	388: 'text', // KEY_TEXT (teletext): in the menu the phone remote's QR code
	116: 'power', // KEY_POWER
	142: 'sleep', // KEY_SLEEP
	356: 'power', // KEY_POWER2
	// desktop keyboard letters, as in keys.ts
	34: 'guide', // KEY_G
	23: 'info', // KEY_I
	20: 'tv', // KEY_T
	30: 'av', // KEY_A
	19: 'radio', // KEY_R
	33: 'fav', // KEY_F
	50: 'menu', // KEY_M
	25: 'pip', // KEY_P
	17: 'pipSwap', // KEY_W
	57: 'playPause', // KEY_SPACE
	35: 'help', // KEY_H
};

// KEY_1 … KEY_9 = 2 … 10, KEY_0 = 11; keypad KP7 71 KP8 72 KP9 73, KP4 75 …,
// KP1 79 …, KP0 82
const digits: Record<number, number> = { 11: 0, 82: 0, 71: 7, 72: 8, 73: 9, 75: 4, 76: 5, 77: 6, 79: 1, 80: 2, 81: 3 };
for (let d = 1; d <= 9; d++) digits[d + 1] = d;

// KEY_EXIT, KEY_BACK, KEY_HOME (neutrino's "home" is the remotes' exit),
// KEY_BACKSPACE, KEY_LAST (the back key beside EXIT of the hd6x remotes)
const backKeys = new Set([174, 158, 102, 14, 405]);
// KEY_TV, KEY_TV2
const tvKeys = new Set([377, 378]);
const HOLD_MS = 700;

export interface RawKey {
	code: number;
	value: number;
	device?: string;
	age?: number;
}

export function installRemote(dispatch: (e: ActionEvent) => void): () => void {
	const keylog = new URLSearchParams(location.search).has('keylog');
	let painting = false; // an action went out, its frame is not drawn yet
	let hold: { code: number; timer: number; long: boolean } | null = null;

	const send = (ev: ActionEvent, raw: RawKey) => {
		const t0 = performance.now();
		painting = true;
		dispatch(ev);
		const tJs = performance.now() - t0;
		// the frame after next has the change on the screen
		requestAnimationFrame(() =>
			requestAnimationFrame(() => {
				painting = false;
				if (keylog)
					console.info(
						`key ${raw.code}/${raw.value} ${ev.action}: ${Math.round((raw.age ?? 0) + performance.now() - t0)} ms to the screen` +
							` (${Math.round(raw.age ?? 0)} ms to the page, ${Math.round(tJs)} ms handler)`,
					);
			}),
		);
	};

	const onKey = (e: Event) => {
		const raw = (e as CustomEvent<RawKey>).detail;
		if (!raw) return;
		const { code, value } = raw;

		const twofold: [Action, Action] | null = backKeys.has(code) ? ['back', 'exit'] : tvKeys.has(code) ? ['tv', 'av'] : null;
		if (twofold) {
			if (value === 1) {
				if (hold) clearTimeout(hold.timer);
				const h = { code, long: false, timer: 0 };
				h.timer = window.setTimeout(() => {
					h.long = true;
					send({ action: twofold[1], repeat: false }, raw);
				}, HOLD_MS);
				hold = h;
			} else if (value === 0 && hold && hold.code === code) {
				clearTimeout(hold.timer);
				if (!hold.long) send({ action: twofold[0], repeat: false }, raw);
				hold = null;
			}
			return;
		}

		if (value === 0) return;
		const repeat = value === 2;
		if (repeat && painting) return; // the box is behind: let it catch up

		const d = digits[code];
		if (d !== undefined) {
			send({ action: 'digit', digit: d, repeat }, raw);
			return;
		}
		const action = byCode[code];
		if (action) send({ action, repeat }, raw);
		else if (keylog && value === 1) console.info(`key ${code} from "${raw.device ?? '?'}": not mapped`);
	};

	window.addEventListener('evo-key', onKey);
	return () => {
		window.removeEventListener('evo-key', onKey);
		if (hold) clearTimeout(hold.timer);
	};
}
