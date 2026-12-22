/* The web interface's settings: the TV interface's sections
 * (screens/Settings.tsx) as forms. Shown as the modules offer them;
 * reading needs no login, every change does (port 80). */
import { useEffect, useState } from 'react';
import type { Backend } from '../api/backend';
import { t } from '../lib/i18n';
import type { SP } from './settings/common';
import { ReceptionSection } from './settings/Reception';
import { TunerShareSection } from './settings/TunerShare';
import { WaipuSection } from './settings/Waipu';
import { ChannelsSection } from './settings/Channels';
import { EpgSection } from './settings/Epg';
import { MetadataSection } from './settings/Metadata';
import { DecryptionSection } from './settings/Decryption';
import { PictureSoundSection } from './settings/PictureSound';
import { AppearanceSection } from './settings/Appearance';
import { SystemSection } from './settings/System';
import { InfoSection } from './settings/Info';

interface Section {
	id: string;
	label: string;
	hint: string;
	view: (p: SP) => JSX.Element;
	/** shown when a running module offers one of these */
	needs?: string[];
}

// as screens/Settings.tsx
const SECTIONS: Section[] = [
	{ id: 'reception', label: 'Empfang', hint: 'Tuner, Suchlauf, IPTV', view: (p) => <ReceptionSection {...p} />, needs: ['tuners', 'iptv'] },
	{ id: 'tunershare', label: 'Tuner-Sharing', hint: 'Tuner anderer Boxen im Heimnetz', view: (p) => <TunerShareSection {...p} />, needs: ['tunershare'] },
	{ id: 'waiputv', label: 'waipu.tv', hint: 'Anmeldung, Sender, TV-Programm', view: (p) => <WaipuSection {...p} />, needs: ['waiputv'] },
	{ id: 'channels', label: 'Senderverwaltung', hint: 'Listen, Favoriten, Gruppen', view: (p) => <ChannelsSection {...p} />, needs: ['channel-lists'] },
	{ id: 'epg', label: 'TV-Programm', hint: 'Quellen, XMLTV, Zeitzone', view: (p) => <EpgSection {...p} />, needs: ['epg'] },
	{ id: 'metadata', label: 'Film- & Serieninfos', hint: 'TMDB, TheTVDB', view: (p) => <MetadataSection {...p} />, needs: ['tmdb', 'tvdb'] },
	{ id: 'decryption', label: 'Entschlüsselung', hint: 'Softcams, CI-Module', view: (p) => <DecryptionSection {...p} />, needs: ['softcam', 'ci'] },
	{ id: 'av', label: 'Bild & Ton', hint: 'Auflösung, Format, Audio', view: (p) => <PictureSoundSection {...p} />, needs: ['player'] },
	{ id: 'appearance', label: 'Darstellung', hint: 'Farbschema', view: (p) => <AppearanceSection {...p} />, needs: ['themes'] },
	{ id: 'system', label: 'System', hint: 'Sprache, Netzwerk, Updates', view: (p) => <SystemSection {...p} /> },
	{ id: 'info', label: 'Info', hint: 'Gerät, Speicher, Module', view: (p) => <InfoSection {...p} /> },
];

export function SettingsPane({ api, notify, fail }: { api: Backend; notify: (s: string, error?: boolean) => void; fail: (e: unknown) => void }) {
	const [features, setFeatures] = useState<Set<string> | null>(null);
	useEffect(() => {
		const load = () =>
			api.modules().then(
				(m) => setFeatures(new Set(m.features)),
				() => setFeatures(new Set()),
			);
		load();
		return api.subscribe((e) => e.type === 'modules' && setFeatures(new Set(e.features)));
	}, [api]);
	const has = (...f: string[]) => !!features && f.some((x) => features.has(x));
	const sections = SECTIONS.filter((s) => !s.needs || has(...s.needs));
	const fromHash = () => location.hash.split('/')[1];
	const [cur, setCur] = useState<string>(fromHash() ?? 'av');
	useEffect(() => {
		const onHash = () => {
			const id = fromHash();
			if (id) setCur(id);
		};
		window.addEventListener('hashchange', onHash);
		return () => window.removeEventListener('hashchange', onHash);
	}, []);
	if (!features) return <div className="wi-spin static" />;
	const sec = sections.find((s) => s.id === cur) ?? sections[0];
	const go = (id: string) => {
		setCur(id);
		history.replaceState(null, '', '#settings/' + id);
	};
	return (
		<div className="wi-settings">
			<nav className="wi-settings__nav">
				{sections.map((s) => (
					<button key={s.id} className={s.id === sec.id ? 'on' : ''} onClick={() => go(s.id)}>
						{t(s.label)}
						<small>{t(s.hint)}</small>
					</button>
				))}
			</nav>
			<div className="wi-settings__body" key={sec.id}>
				{sec.view({ api, notify, fail, has })}
			</div>
		</div>
	);
}
