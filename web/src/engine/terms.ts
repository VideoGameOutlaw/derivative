// Hash-consed terms and Brzozowski derivatives.
import { ALL, has, intersect, keyOf, showChar, showChars, union, type Chars } from './chars.ts';
import type { Ast } from './parse.ts';

export interface Term {
  readonly id: number;
  readonly kind: 'none' | 'eps' | 'set' | 'cat' | 'alt' | 'and' | 'not' | 'rep';
  readonly nullable: boolean;
  readonly kids: readonly Term[];
  readonly set: Chars;
  readonly min: number;
  readonly max: number;
}

export class Terms {
  private table = new Map<string, Term>();
  private memo = new Map<string, Term>();
  readonly none: Term;
  readonly eps: Term;
  readonly any: Term;
  readonly top: Term;

  constructor() {
    this.none = this.make('none', false, []);
    this.eps = this.make('eps', true, []);
    this.any = this.set(ALL);
    this.top = this.rep(this.any, 0, Infinity);
  }
  get size(): number { return this.table.size; }

  private make(kind: Term['kind'], nullable: boolean, kids: readonly Term[], set: Chars = [], min = 0, max = 0): Term {
    const key = `${kind}|${kids.map((k) => k.id).join(',')}|${keyOf(set)}|${min}|${max}`;
    let t = this.table.get(key);
    if (!t) {
      t = { id: this.table.size, kind, nullable, kids, set, min, max };
      this.table.set(key, t);
    }
    return t;
  }
  set(s: Chars): Term { return s.length === 0 ? this.none : this.make('set', false, [], s); }
  cat(a: Term, b: Term): Term {
    if (a === this.none || b === this.none) return this.none;
    if (a === this.eps) return b;
    if (b === this.eps) return a;
    if (a.kind === 'cat') return this.cat(a.kids[0]!, this.cat(a.kids[1]!, b));
    return this.make('cat', a.nullable && b.nullable, [a, b]);
  }
  alt(...input: Term[]): Term { return this.combine('alt', input); }
  and(...input: Term[]): Term { return this.combine('and', input); }
  private combine(kind: 'alt' | 'and', input: Term[]): Term {
    const zero = kind === 'alt' ? this.none : this.top, one = kind === 'alt' ? this.top : this.none;
    let merged: Chars | undefined;
    const rest = new Set<Term>();
    for (const t of input.flatMap((x) => (x.kind === kind ? x.kids : [x]))) {
      if (t === zero) continue;
      if (t.kind === 'set') merged = merged === undefined ? t.set : kind === 'alt' ? union(merged, t.set) : intersect(merged, t.set);
      else rest.add(t);
    }
    if (merged !== undefined) rest.add(this.set(merged));
    if (rest.has(one)) return one;
    const kids = [...rest].sort((a, b) => a.id - b.id);
    if (kids.length === 0) return zero;
    if (kids.length === 1) return kids[0]!;
    return this.make(kind, kind === 'alt' ? kids.some((k) => k.nullable) : kids.every((k) => k.nullable), kids);
  }
  not(a: Term): Term {
    if (a.kind === 'not') return a.kids[0]!;
    if (a === this.none) return this.top;
    if (a === this.top) return this.none;
    return this.make('not', !a.nullable, [a]);
  }
  rep(a: Term, min: number, max: number): Term {
    if (max === 0 || a === this.eps) return this.eps;
    if (a === this.none) return min === 0 ? this.eps : this.none;
    if (min === 1 && max === 1) return a;
    if (a.kind === 'rep' && a.min === 0 && a.max === Infinity && max === Infinity) return a;
    if (a.nullable) min = 0;
    return this.make('rep', min === 0, [a], [], min, max);
  }
  from(ast: Ast): Term {
    switch (ast.kind) {
      case 'empty': return this.eps;
      case 'chars': return this.set(ast.set);
      case 'concat': return ast.kids.reduceRight<Term>((t, k) => this.cat(this.from(k), t), this.eps);
      case 'alt': return this.alt(...ast.kids.map((k) => this.from(k)));
      case 'and': return this.and(...ast.kids.map((k) => this.from(k)));
      case 'not': return this.not(this.from(ast.kid));
      case 'group': return this.from(ast.kid);
      case 'repeat': return this.rep(this.from(ast.kid), ast.min, ast.max);
    }
  }
  derive(t: Term, c: number): Term {
    switch (t.kind) {
      case 'none': case 'eps': return this.none;
      case 'set': return has(t.set, c) ? this.eps : this.none;
    }
    const key = `${t.id}:${c}`;
    const hit = this.memo.get(key);
    if (hit) return hit;
    const d = (k: Term): Term => this.derive(k, c);
    let out: Term;
    switch (t.kind) {
      case 'cat': {
        const [a, b] = t.kids as [Term, Term];
        out = this.cat(d(a), b);
        if (a.nullable) out = this.alt(out, d(b));
        break;
      }
      case 'alt': out = this.alt(...t.kids.map(d)); break;
      case 'and': out = this.and(...t.kids.map(d)); break;
      case 'not': out = this.not(d(t.kids[0]!)); break;
      case 'rep': out = this.cat(d(t.kids[0]!), this.rep(t.kids[0]!, Math.max(0, t.min - 1), t.max - 1)); break;
    }
    this.memo.set(key, out);
    return out;
  }
  matches(t: Term, text: string): boolean {
    for (const ch of text) t = this.derive(t, ch.codePointAt(0)!);
    return t.nullable;
  }
}

// Prints a term with as few parentheses as precedence allows.
export function show(t: Term, level = 0): string {
  const wrap = (mine: number, s: string): string => (mine < level ? `(${s})` : s);
  switch (t.kind) {
    case 'none': return '∅';
    case 'eps': return 'ε';
    case 'set': {
      if (t.set.length === 1 && t.set[0]![0] === t.set[0]![1]) return showChar(t.set[0]![0]);
      const s = showChars(t.set);
      return s === 'any' ? 'Σ' : s === '.' ? '.' : s.startsWith('not ') ? `[^${s.slice(4).replaceAll(' ', '')}]` : `[${s.replaceAll(' ', '')}]`;
    }
    case 'alt': return wrap(0, t.kids.map((k) => show(k, 1)).join(' | '));
    case 'and': return wrap(1, t.kids.map((k) => show(k, 2)).join(' & '));
    case 'cat': return wrap(2, show(t.kids[0]!, 3) + show(t.kids[1]!, 2));
    case 'not': return `¬${show(t.kids[0]!, 4)}`;
    case 'rep': {
      const q = t.max === Infinity ? (t.min === 0 ? '*' : t.min === 1 ? '+' : `{${t.min},}`)
        : t.min === 0 && t.max === 1 ? '?' : t.min === t.max ? `{${t.min}}` : `{${t.min},${t.max}}`;
      return show(t.kids[0]!, 4) + q;
    }
  }
}
