/* A QR code (ISO/IEC 18004) of a short text: byte mode (UTF-8), error
 * correction level M, versions 1 to 10 (up to 213 bytes) — enough for an
 * address. The steps follow Project Nayuki's QR Code generator (MIT),
 * reduced to what that needs. qrMatrix() gives the modules, true = dark;
 * the quiet zone (4 modules) is the caller's. */

// level M, versions 1–10: error correction codewords per block, blocks
const ECC_PER_BLOCK = [10, 16, 26, 18, 24, 16, 18, 22, 22, 26];
const BLOCKS = [1, 1, 1, 2, 2, 4, 4, 4, 5, 5];
const FORMAT_M = 0; // the level's two format bits

/** modules of the data area (all but the function patterns) */
function rawModules(ver: number): number {
	let n = (16 * ver + 128) * ver + 64;
	if (ver >= 2) {
		const align = Math.floor(ver / 7) + 2;
		n -= (25 * align - 10) * align - 55;
		if (ver >= 7) n -= 36;
	}
	return n;
}

const dataCodewords = (ver: number) => Math.floor(rawModules(ver) / 8) - ECC_PER_BLOCK[ver - 1] * BLOCKS[ver - 1];

/* ---- Reed–Solomon over GF(256), polynomial 0x11D */

function gfMul(x: number, y: number): number {
	let z = 0;
	for (let i = 7; i >= 0; i--) {
		z = (z << 1) ^ ((z >>> 7) * 0x11d);
		z ^= ((y >>> i) & 1) * x;
	}
	return z & 0xff;
}

function rsDivisor(degree: number): number[] {
	const r = new Array<number>(degree).fill(0);
	r[degree - 1] = 1;
	let root = 1;
	for (let i = 0; i < degree; i++) {
		for (let j = 0; j < r.length; j++) {
			r[j] = gfMul(r[j], root);
			if (j + 1 < r.length) r[j] ^= r[j + 1];
		}
		root = gfMul(root, 0x02);
	}
	return r;
}

/** the error correction codewords of `data` */
export function rsRemainder(data: number[], degree: number): number[] {
	const div = rsDivisor(degree);
	const r = new Array<number>(degree).fill(0);
	for (const b of data) {
		const f = b ^ (r.shift() as number);
		r.push(0);
		div.forEach((d, i) => (r[i] ^= gfMul(d, f)));
	}
	return r;
}

/** the 15 format bits of level M and `mask` (BCH code, XOR 0x5412) */
export function formatBits(mask: number): number {
	const data = (FORMAT_M << 3) | mask;
	let rem = data;
	for (let i = 0; i < 10; i++) rem = (rem << 1) ^ ((rem >>> 9) * 0x537);
	return ((data << 10) | rem) ^ 0x5412;
}

/* ---- the symbol */

class QrSymbol {
	readonly size: number;
	readonly mod: boolean[][];
	readonly fn: boolean[][];

	constructor(readonly ver: number) {
		this.size = ver * 4 + 17;
		this.mod = Array.from({ length: this.size }, () => new Array<boolean>(this.size).fill(false));
		this.fn = Array.from({ length: this.size }, () => new Array<boolean>(this.size).fill(false));
	}

	set(x: number, y: number, dark: boolean) {
		this.mod[y][x] = dark;
		this.fn[y][x] = true;
	}

	functionPatterns() {
		const s = this.size;
		for (let i = 0; i < s; i++) {
			this.set(6, i, i % 2 === 0);
			this.set(i, 6, i % 2 === 0);
		}
		this.finder(3, 3);
		this.finder(s - 4, 3);
		this.finder(3, s - 4);
		const pos = this.alignmentPositions();
		const n = pos.length;
		for (let i = 0; i < n; i++)
			for (let j = 0; j < n; j++) {
				if ((i === 0 && j === 0) || (i === 0 && j === n - 1) || (i === n - 1 && j === 0)) continue;
				for (let dy = -2; dy <= 2; dy++) for (let dx = -2; dx <= 2; dx++) this.set(pos[i] + dx, pos[j] + dy, Math.max(Math.abs(dx), Math.abs(dy)) !== 1);
			}
		this.format(0); // reserved now, written again with the mask
		this.version();
	}

	finder(x: number, y: number) {
		for (let dy = -4; dy <= 4; dy++)
			for (let dx = -4; dx <= 4; dx++) {
				const d = Math.max(Math.abs(dx), Math.abs(dy));
				const xx = x + dx;
				const yy = y + dy;
				if (xx >= 0 && xx < this.size && yy >= 0 && yy < this.size) this.set(xx, yy, d !== 2 && d !== 4);
			}
	}

	alignmentPositions(): number[] {
		if (this.ver === 1) return [];
		const n = Math.floor(this.ver / 7) + 2;
		const step = Math.ceil((this.ver * 4 + 4) / (n * 2 - 2)) * 2;
		const r = [6];
		for (let p = this.size - 7; r.length < n; p -= step) r.splice(1, 0, p);
		return r;
	}

	format(mask: number) {
		const bits = formatBits(mask);
		const bit = (i: number) => ((bits >>> i) & 1) !== 0;
		const s = this.size;
		for (let i = 0; i <= 5; i++) this.set(8, i, bit(i));
		this.set(8, 7, bit(6));
		this.set(8, 8, bit(7));
		this.set(7, 8, bit(8));
		for (let i = 9; i < 15; i++) this.set(14 - i, 8, bit(i));
		for (let i = 0; i < 8; i++) this.set(s - 1 - i, 8, bit(i));
		for (let i = 8; i < 15; i++) this.set(8, s - 15 + i, bit(i));
		this.set(8, s - 8, true); // the dark module
	}

	version() {
		if (this.ver < 7) return;
		let rem = this.ver;
		for (let i = 0; i < 12; i++) rem = (rem << 1) ^ ((rem >>> 11) * 0x1f25);
		const bits = (this.ver << 12) | rem;
		for (let i = 0; i < 18; i++) {
			const dark = ((bits >>> i) & 1) !== 0;
			const a = this.size - 11 + (i % 3);
			const b = Math.floor(i / 3);
			this.set(a, b, dark);
			this.set(b, a, dark);
		}
	}

	/** the codewords, zig-zag in two-module columns from the bottom right */
	codewords(data: number[]) {
		const s = this.size;
		let i = 0;
		for (let right = s - 1; right >= 1; right -= 2) {
			if (right === 6) right = 5;
			for (let v = 0; v < s; v++)
				for (let j = 0; j < 2; j++) {
					const x = right - j;
					const up = ((right + 1) & 2) === 0;
					const y = up ? s - 1 - v : v;
					if (!this.fn[y][x] && i < data.length * 8) {
						this.mod[y][x] = ((data[i >>> 3] >>> (7 - (i & 7))) & 1) !== 0;
						i++;
					}
				}
		}
	}

	mask(m: number) {
		for (let y = 0; y < this.size; y++)
			for (let x = 0; x < this.size; x++) {
				let inv: boolean;
				switch (m) {
					case 0: inv = (x + y) % 2 === 0; break;
					case 1: inv = y % 2 === 0; break;
					case 2: inv = x % 3 === 0; break;
					case 3: inv = (x + y) % 3 === 0; break;
					case 4: inv = (Math.floor(x / 3) + Math.floor(y / 2)) % 2 === 0; break;
					case 5: inv = ((x * y) % 2) + ((x * y) % 3) === 0; break;
					case 6: inv = (((x * y) % 2) + ((x * y) % 3)) % 2 === 0; break;
					default: inv = (((x + y) % 2) + ((x * y) % 3)) % 2 === 0;
				}
				if (inv && !this.fn[y][x]) this.mod[y][x] = !this.mod[y][x];
			}
	}

	/** the penalty of ISO/IEC 18004 7.8.3: runs, 2×2 blocks, finder-like
	 *  patterns, dark/light balance */
	penalty(): number {
		const s = this.size;
		let p = 0;
		const lines: string[] = [];
		for (let y = 0; y < s; y++) lines.push(this.mod[y].map((d) => (d ? '1' : '0')).join(''));
		for (let x = 0; x < s; x++) lines.push(this.mod.map((row) => (row[x] ? '1' : '0')).join(''));
		for (const l of lines) {
			for (const run of l.match(/0{5,}|1{5,}/g) ?? []) p += run.length - 2;
			const padded = '0000' + l + '0000';
			for (let i = padded.indexOf('1011101'); i >= 0; i = padded.indexOf('1011101', i + 1))
				if (padded.slice(i - 4, i) === '0000' || padded.slice(i + 7, i + 11) === '0000') p += 40;
		}
		let dark = 0;
		for (let y = 0; y < s; y++)
			for (let x = 0; x < s; x++) {
				if (this.mod[y][x]) dark++;
				if (x < s - 1 && y < s - 1) {
					const c = this.mod[y][x];
					if (c === this.mod[y][x + 1] && c === this.mod[y + 1][x] && c === this.mod[y + 1][x + 1]) p += 3;
				}
			}
		const total = s * s;
		p += Math.max(0, Math.ceil(Math.abs(dark * 20 - total * 10) / total) - 1) * 10;
		return p;
	}
}

/** data codewords of `bytes` for `ver`: mode, count, data, terminator, padding */
function encodeData(bytes: Uint8Array, ver: number): number[] {
	const bits: number[] = [];
	const put = (v: number, n: number) => {
		for (let i = n - 1; i >= 0; i--) bits.push((v >>> i) & 1);
	};
	put(0b0100, 4);
	put(bytes.length, ver < 10 ? 8 : 16);
	bytes.forEach((b) => put(b, 8));
	const cap = dataCodewords(ver) * 8;
	put(0, Math.min(4, cap - bits.length));
	put(0, (8 - (bits.length % 8)) % 8);
	const out: number[] = [];
	for (let i = 0; i < bits.length; i += 8) out.push(bits.slice(i, i + 8).reduce((a, b) => (a << 1) | b, 0));
	for (let pad = 0xec; out.length < dataCodewords(ver); pad ^= 0xec ^ 0x11) out.push(pad);
	return out;
}

/** blocks with their error correction, interleaved */
export function withEcc(data: number[], ver: number): number[] {
	const blocks = BLOCKS[ver - 1];
	const ecc = ECC_PER_BLOCK[ver - 1];
	const raw = Math.floor(rawModules(ver) / 8);
	const short = blocks - (raw % blocks);
	const shortLen = Math.floor(raw / blocks);
	const all: number[][] = [];
	for (let i = 0, k = 0; i < blocks; i++) {
		const d = data.slice(k, k + shortLen - ecc + (i < short ? 0 : 1));
		k += d.length;
		const e = rsRemainder(d, ecc);
		if (i < short) d.push(0); // placeholder, skipped below
		all.push(d.concat(e));
	}
	const out: number[] = [];
	for (let i = 0; i < all[0].length; i++)
		all.forEach((b, j) => {
			if (i !== shortLen - ecc || j >= short) out.push(b[i]);
		});
	return out;
}

/** the QR code of `text`, or null when it is too long */
export function qrMatrix(text: string): boolean[][] | null {
	const bytes = new TextEncoder().encode(text);
	let ver = 1;
	while (ver <= 10 && 4 + (ver < 10 ? 8 : 16) + bytes.length * 8 > dataCodewords(ver) * 8) ver++;
	if (ver > 10) return null;
	const sym = new QrSymbol(ver);
	sym.functionPatterns();
	sym.codewords(withEcc(encodeData(bytes, ver), ver));
	let best = -1;
	let bestP = Infinity;
	for (let m = 0; m < 8; m++) {
		sym.mask(m);
		sym.format(m);
		const p = sym.penalty();
		if (p < bestP) {
			bestP = p;
			best = m;
		}
		sym.mask(m); // undo (XOR)
	}
	sym.mask(best);
	sym.format(best);
	return sym.mod;
}
