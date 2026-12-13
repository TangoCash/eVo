import type { ReactNode } from 'react';
import type { LucideIcon } from 'lucide-react';
import { Group, Nav } from './Nav';
import { focusedByUser } from '../nav/spatial';
import { Clock } from './display';
import './PageHeader.css';

export interface Tab<T extends string> {
	id: T;
	label: string;
	count?: number;
}

/* page title with an icon, optional tabs, and the clock */
export function PageHeader<T extends string>({ icon: Icon, title, tabs, tab, onTab, extra }: { icon: LucideIcon; title: ReactNode; tabs?: Tab<T>[]; tab?: T; onTab?: (t: T) => void; extra?: ReactNode }) {
	return (
		<header className="phead">
			<div className="phead__title">
				<Icon className="phead__icon" />
				<h1>{title}</h1>
			</div>
			{tabs && (
				<Group id="tabs" className="phead__tabs">
					{tabs.map((t) => (
						<Nav key={t.id} id={`tab-${t.id}`} className={`phead__tab ${t.id === tab ? 'phead__tab--on' : ''}`} onOk={() => onTab?.(t.id)} onFocus={() => focusedByUser(document.activeElement) && onTab?.(t.id)}>
							{t.label}
							{t.count !== undefined && <span className="phead__count num">{t.count}</span>}
						</Nav>
					))}
				</Group>
			)}
			<div className="phead__extra">
				{extra}
				<Clock />
			</div>
		</header>
	);
}
