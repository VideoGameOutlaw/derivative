// Sets of code points as sorted, disjoint, inclusive ranges.
export type Range = readonly [number, number];
export type Chars = readonly Range[];

export const MAX = 0x10ffff;
export const ALL: Chars = [[0, 0xd7ff], [0xe000, MAX]];

export function normalise(input: readonly Range[]): Chars {
  const sorted = [...input].sort((a, b) => a[0] - b[0]);
  const out: [number, number][] = [];
  for (const [lo, hi] of sorted) {
    const last = out[out.length - 1];
    if (last && lo <= last[1] + 1) last[1] = Math.max(last[1], hi);
    else out.push([lo, hi]);
  }
  return out;
}
export const union = (a: Chars, b: Chars): Chars => normalise([...a, ...b]);

export function intersect(a: Chars, b: Chars): Chars {
  const out: Range[] = [];
  let i = 0, j = 0;
  while (i < a.length && j < b.length) {
    const x = a[i]!, y = b[j]!;
    const lo = Math.max(x[0], y[0]), hi = Math.min(x[1], y[1]);
    if (lo <= hi) out.push([lo, hi]);
    if (x[1] < y[1]) i++; else j++;
  }
  return out;
}
export function complement(a: Chars): Chars {
  const out: Range[] = [];
  let next = 0;
  for (const [lo, hi] of a) {
    if (lo > next) out.push([next, lo - 1]);
    next = hi + 1;
  }
  if (next <= MAX) out.push([next, MAX]);
  return intersect(out, ALL);
}
export const has = (a: Chars, c: number): boolean => a.some(([lo, hi]) => c >= lo && c <= hi);
export const keyOf = (a: Chars): string => a.map(([lo, hi]) => `${lo}-${hi}`).join(',');

export function showChar(c: number): string {
  const named: Record<number, string> = { 10: '\\n', 9: '\\t', 13: '\\r', 32: '␣' };
  return named[c] ?? (c < 32 || c === 127 ? `\\x${c.toString(16).padStart(2, '0')}` : String.fromCodePoint(c));
}
export function showChars(a: Chars): string {
  if (a.length === 0) return '∅';
  const total = a.reduce((n, [lo, hi]) => n + hi - lo + 1, 0);
  if (total === 0x110000 - 0x800) return 'any';
  if (total > 0x80000) {
    const rest = complement(a);
    return rest.length === 1 && rest[0]![0] === 10 && rest[0]![1] === 10 ? '.' : `not ${list(rest)}`;
  }
  return list(a);
}
function list(a: Chars): string {
  const parts = a.map(([lo, hi]) =>
    lo === hi ? showChar(lo) : hi === lo + 1 ? `${showChar(lo)} ${showChar(hi)}` : `${showChar(lo)}–${showChar(hi)}`);
  return parts.length > 5 ? `${parts.slice(0, 4).join(' ')} …` : parts.join(' ');
}

// Splits the code space into the coarsest classes no given set can tell apart.
export interface Alphabet { classes: Chars[]; sample: number[] }

export function alphabet(sets: readonly Chars[]): Alphabet {
  const cuts = new Set<number>([0, 0xe000]);
  for (const s of sets) for (const [lo, hi] of s) { cuts.add(lo); cuts.add(hi + 1); }
  const points = [...cuts].filter((c) => c <= MAX && (c < 0xd800 || c > 0xdfff)).sort((a, b) => a - b);
  const groups = new Map<string, Range[]>();
  points.forEach((lo, i) => {
    let hi = (points[i + 1] ?? MAX + 1) - 1;
    if (lo < 0xd800 && hi >= 0xd800) hi = 0xd7ff;
    const signature = sets.map((s) => (has(s, lo) ? '1' : '0')).join('');
    const g = groups.get(signature);
    if (g) g.push([lo, hi]); else groups.set(signature, [[lo, hi]]);
  });
  const classes = [...groups.values()].map(normalise);
  return { classes, sample: classes.map((c) => c[0]![0]) };
}
export const classOf = (a: Alphabet, c: number): number => a.classes.findIndex((s) => has(s, c));
