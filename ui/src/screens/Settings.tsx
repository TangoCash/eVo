/* Settings: sections on the left (focus shows them), the section's rows on
 * the right. Each section lives in screens/settings/. */
import { useState } from 'react';
import { Antenna, CalendarClock, Clapperboard, Info, KeyRound, ListOrdered, MonitorCog, Network, Palette, Settings as Cog, SlidersHorizontal, Tv } from 'lucide-react';
import type { LucideIcon } from 'lucide-react';
import { useApp } from '../lib/store';
import { useActions } from '../nav/NavProvider';
import { focusById, focusEl } from '../nav/spatial';
import { Group, Layer, Nav } from '../components/Nav';
import { PageHeader } from '../components/PageHeader';
import { t } from '../lib/i18n';
import { ReceptionSettings } from './settings/Reception';
import { TunerShareSettings } from './settings/TunerShare';
import { WaipuSettings } from './settings/Waipu';
import { ChannelSettings } from './settings/Channels';
import { EpgSettingsSection } from './settings/Epg';
import { MetadataSettings } from './settings/Metadata';
import { DecryptionSettings } from './settings/Decryption';
import { PictureSoundSettings } from './settings/PictureSound';
import { SystemSettingsSection } from './settings/System';
import { InfoSection } from './settings/Info';
import { AppearanceSettings } from './settings/Appearance';
import './settings/settings.css';

interface Section {
	id: string;
	label: string;
	hint: string;
	icon: LucideIcon;
	view: () => JSX.Element;
	/** shown when a running module offers one of these (docs/MODULES.md) */
	needs?: string[];
}

const SECTIONS: Section[] = [
	{ id: 'reception', label: 'Empfang', hint: 'Tuner, Suchlauf, IPTV', icon: Antenna, view: () => <ReceptionSettings />, needs: ['tuners', 'iptv'] },
	{ id: 'tunershare', label: 'Tuner-Sharing', hint: 'Tuner anderer Boxen im Heimnetz', icon: Network, view: () => <TunerShareSettings />, needs: ['tunershare'] },
	{ id: 'waiputv', label: 'waipu.tv', hint: 'Anmeldung, Sender, TV-Programm', icon: Tv, view: () => <WaipuSettings />, needs: ['waiputv'] },
	{ id: 'channels', label: 'Senderverwaltung', hint: 'Listen, Favoriten, Gruppen', icon: ListOrdered, view: () => <ChannelSettings />, needs: ['channel-lists'] },
	{ id: 'epg', label: 'TV-Programm', hint: 'Quellen, XMLTV, Zeitzone', icon: CalendarClock, view: () => <EpgSettingsSection />, needs: ['epg'] },
	{ id: 'metadata', label: 'Film- & Serieninfos', hint: 'TMDB, TheTVDB', icon: Clapperboard, view: () => <MetadataSettings />, needs: ['tmdb', 'tvdb'] },
	{ id: 'decryption', label: 'Entschlüsselung', hint: 'Softcams, CI-Module', icon: KeyRound, view: () => <DecryptionSettings />, needs: ['softcam', 'ci'] },
	{ id: 'av', label: 'Bild & Ton', hint: 'Auflösung, Format, Audio', icon: MonitorCog, view: () => <PictureSoundSettings />, needs: ['player'] },
	{ id: 'appearance', label: 'Darstellung', hint: 'Farbschema', icon: Palette, view: () => <AppearanceSettings />, needs: ['themes'] },
	{ id: 'system', label: 'System', hint: 'Sprache, Netzwerk, Updates', icon: SlidersHorizontal, view: () => <SystemSettingsSection /> },
	{ id: 'info', label: 'Info', hint: 'Gerät, Speicher, Quellen', icon: Info, view: () => <InfoSection /> },
];

export function Settings({ section }: { section?: string }) {
	const app = useApp();
	const sections = SECTIONS.filter((s) => !s.needs || app.has(...s.needs));
	const [cur, setCur] = useState(sections.some((s) => s.id === section) ? section! : sections[0].id);
	const sec = sections.find((s) => s.id === cur) ?? sections[0];

	useActions((e) => {
		if (e.action === 'back') {
			// back from the rows goes to the section list first
			const inRail = document.activeElement?.closest('.settings__rail');
			if (!inRail && focusById(`sec-${sec.id}`)) return true;
			app.back();
			return true;
		}
	});

	return (
		<Layer priority={5} className="page settings" help="settings">
			<PageHeader icon={Cog} title={t('Einstellungen')} />
			<div className="settings__body">
				<Group id="settings-rail" className="settings__rail">
					{sections.map((s) => (
						<Nav
							key={s.id}
							id={`sec-${s.id}`}
							className={`srail ${s.id === sec.id ? 'srail--on' : ''}`}
							autoFocus={s.id === sec.id}
							onFocus={() => {
								setCur(s.id);
								// kept in the screen stack: a change of the language remounts
								// the screens, and this one opens on its section again
								app.go({ name: 'settings', section: s.id });
							}}
							onOk={() => focusFirstRow()}
							onAction={(e) => {
								if (e.action === 'right') return focusFirstRow() || undefined;
							}}
						>
							<s.icon className="srail__icon" />
							<span className="srail__text">
								<span className="srail__label">{t(s.label)}</span>
								<span className="srail__hint">{t(s.hint)}</span>
							</span>
						</Nav>
					))}
				</Group>
				<div className="settings__content" data-nav-scroll="" key={sec.id} data-help={`settings/${sec.id}`}>
					<h2 className="settings__title">{t(sec.label)}</h2>
					{sec.view()}
				</div>
			</div>
		</Layer>
	);
}

function focusFirstRow(): boolean {
	return focusEl(document.querySelector<HTMLElement>('.settings__content [data-nav]:not([data-nav-disabled])'));
}
