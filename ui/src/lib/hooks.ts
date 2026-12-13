import { useCallback, useEffect, useRef, useState } from 'react';

export interface Async<T> {
	data: T | undefined;
	error: Error | undefined;
	loading: boolean;
	reload: () => void;
	set: (v: T) => void;
}

/* runs a loader on mount and when deps change; keeps the last data while reloading */
export function useAsync<T>(load: () => Promise<T>, deps: unknown[]): Async<T> {
	const [data, setData] = useState<T>();
	const [error, setError] = useState<Error>();
	const [loading, setLoading] = useState(true);
	const [tick, setTick] = useState(0);
	const loader = useRef(load);
	loader.current = load;

	useEffect(() => {
		let alive = true;
		setLoading(true);
		setError(undefined);
		loader.current().then(
			(v) => {
				if (!alive) return;
				setData(v);
				setLoading(false);
			},
			(e) => {
				if (!alive) return;
				setError(e instanceof Error ? e : new Error(String(e)));
				setLoading(false);
			},
		);
		return () => {
			alive = false;
		};
		// eslint-disable-next-line react-hooks/exhaustive-deps
	}, [...deps, tick]);

	const reload = useCallback(() => setTick((t) => t + 1), []);
	return { data, error, loading, reload, set: setData };
}

/* the time, ticking on the full minute (or every `ms`) */
export function useNow(ms = 0): number {
	const [t, setT] = useState(() => Date.now());
	useEffect(() => {
		let timer: number;
		const schedule = () => {
			const wait = ms || 60000 - (Date.now() % 60000) + 20;
			timer = window.setTimeout(() => {
				setT(Date.now());
				schedule();
			}, wait);
		};
		schedule();
		return () => window.clearTimeout(timer);
	}, [ms]);
	return t;
}

/* a value that falls back to undefined after `ms` without being set again */
export function useTransient<T>(ms: number): [T | undefined, (v: T) => void, () => void] {
	const [v, setV] = useState<T>();
	const timer = useRef<number>();
	const show = useCallback(
		(x: T) => {
			setV(x);
			window.clearTimeout(timer.current);
			timer.current = window.setTimeout(() => setV(undefined), ms);
		},
		[ms],
	);
	const hide = useCallback(() => {
		window.clearTimeout(timer.current);
		setV(undefined);
	}, []);
	useEffect(() => () => window.clearTimeout(timer.current), []);
	return [v, show, hide];
}
