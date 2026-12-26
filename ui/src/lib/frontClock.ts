/* Says when the box's text display goes over to the clock: while watching TV
   without a key of the remote, a zap or a change of the volume for a while; not
   in a menu, a list or a dialog, nor when a file plays. The next key brings
   the channel back; on a zap and the volume the display does that itself. */
import { useEffect } from 'react';
import type { Backend } from '../api/backend';

const QUIET_MS = 5000;

/** nothing but the live picture: its layer alone, a banner may be on it */
function watchingTv(): boolean {
	const layers = document.querySelectorAll<HTMLElement>('[data-nav-layer]');
	const help = layers[0]?.dataset.help ?? '';
	return layers.length === 1 && Number(layers[0].dataset.navLayer) > 0 && help.startsWith('tv') && help !== 'tv/playback';
}

export function useFrontClock(api: Backend, there: boolean) {
	useEffect(() => {
		if (!there) return;
		let timer = 0;
		let clock = false;
		let gone = false;
		const show = (what: 'clock' | 'channel') => {
			clock = what === 'clock';
			api.frontpanelShow(what).catch(() => {});
		};
		const again = () => {
			clearTimeout(timer);
			timer = window.setTimeout(() => (watchingTv() ? show('clock') : again()), QUIET_MS);
		};
		const onKey = () => {
			if (clock) show('channel');
			again();
		};
		let stop = () => {};
		api.frontpanel().then(
			(f) => {
				if (gone || f.kind !== 'text') return;
				window.addEventListener('evo-key', onKey);
				const unsubscribe = api.subscribe((e) => {
					if (e.type !== 'zap' && e.type !== 'volume' && e.type !== 'standby') return;
					clock = false;
					again();
				});
				again();
				stop = () => {
					window.removeEventListener('evo-key', onKey);
					unsubscribe();
					clearTimeout(timer);
				};
			},
			() => {},
		);
		return () => {
			gone = true;
			stop();
		};
	}, [api, there]);
}
