// Thompson NFA, subset construction, derivative automaton and Hopcroft.
import { classOf, has, type Alphabet, type Chars } from './chars.ts';
import type { Ast } from './parse.ts';
import { Terms, type Term } from './terms.ts';

export interface NfaEdge { from: number; to: number; set?: Chars; text?: string }
export interface Nfa { size: number; start: number; accept: number; edges: NfaEdge[]; out: NfaEdge[][] }

// Thompson's construction: one entry and one exit per sub-expression.
export function thompson(ast: Ast): Nfa {
  const edges: NfaEdge[] = [];
  let size = 0;
  const state = (): number => size++;
  const eps = (from: number, to: number): void => { edges.push({ from, to }); };
  function build(node: Ast, from: number): number {
    switch (node.kind) {
      case 'empty': return from;
      case 'chars': {
        const to = state();
        edges.push({ from, to, set: node.set, text: node.text });
        return to;
      }
      case 'group': return build(node.kid, from);
      case 'concat': return node.kids.reduce((at, k) => build(k, at), from);
      case 'alt': {
        const ends = node.kids.map((k) => { const s = state(); eps(from, s); return build(k, s); });
        const to = state();
        ends.forEach((e) => eps(e, to));
        return to;
      }
      case 'repeat': {
        let at = from;
        for (let i = 1; i < node.min; i++) at = build(node.kid, at);
        if (node.max === Infinity) {
          const enter = state();
          eps(at, enter);
          const end = build(node.kid, enter);
          eps(end, enter);
          const to = state();
          eps(end, to);
          if (node.min === 0) eps(at, to);
          return to;
        }
        if (node.min > 0) at = build(node.kid, at);
        const skips: number[] = [];
        for (let i = node.min; i < node.max; i++) {
          skips.push(at);
          const enter = state();
          eps(at, enter);
          at = build(node.kid, enter);
        }
        if (skips.length === 0) return at;
        const to = state();
        eps(at, to);
        skips.forEach((s) => eps(s, to));
        return to;
      }
      case 'and': case 'not': throw new Error('intersection and complement have no Thompson construction');
    }
  }
  const start = state();
  const accept = build(ast, start);
  const out: NfaEdge[][] = Array.from({ length: size }, () => []);
  edges.forEach((e) => out[e.from]!.push(e));
  return { size, start, accept, edges, out };
}

export function closure(n: Nfa, states: Iterable<number>): number[] {
  const seen = new Set(states), todo = [...seen];
  while (todo.length) for (const e of n.out[todo.pop()!]!) if (!e.set && !seen.has(e.to)) { seen.add(e.to); todo.push(e.to); }
  return [...seen].sort((a, b) => a - b);
}
export function move(n: Nfa, states: readonly number[], c: number): number[] {
  const to = new Set<number>();
  for (const s of states) for (const e of n.out[s]!) if (e.set && has(e.set, c)) to.add(e.to);
  return closure(n, to);
}

export interface Dfa {
  alphabet: Alphabet;
  start: number;
  next: number[][]; // next[state][class]
  accept: boolean[];
  labels: string[];
  members: number[][]; // NFA states, or states of the larger DFA
  terms?: Term[];
}
export class TooLarge extends Error {}

function explore<T>(alphabet: Alphabet, start: T, key: (t: T) => string, step: (t: T, c: number) => T, limit: number): { items: T[]; next: number[][] } {
  const ids = new Map<string, number>([[key(start), 0]]), items = [start], next: number[][] = [];
  for (let i = 0; i < items.length; i++) {
    next.push(alphabet.sample.map((c) => {
      const t = step(items[i]!, c), k = key(t);
      let id = ids.get(k);
      if (id === undefined) {
        id = items.length;
        if (id >= limit) throw new TooLarge(`more than ${limit} states`);
        ids.set(k, id);
        items.push(t);
      }
      return id;
    }));
  }
  return { items, next };
}
export function subset(n: Nfa, alphabet: Alphabet, limit = 2000): Dfa {
  const { items, next } = explore(alphabet, closure(n, [n.start]), (s) => s.join(), (s, c) => move(n, s, c), limit);
  return { alphabet, start: 0, next, accept: items.map((s) => s.includes(n.accept)), labels: items.map((_, i) => String(i)), members: items };
}
export function derivatives(terms: Terms, root: Term, alphabet: Alphabet, limit = 2000): Dfa {
  const { items, next } = explore(alphabet, root, (t) => String(t.id), (t, c) => terms.derive(t, c), limit);
  return { alphabet, start: 0, next, accept: items.map((t) => t.nullable), labels: items.map((_, i) => String(i)), members: items.map((_, i) => [i]), terms: items };
}

export interface Round { splitter: number[]; cls: number; block: number[]; parts: [number[], number[]] }

// Hopcroft's algorithm, keeping a record of every split.
export function minimise(d: Dfa): { dfa: Dfa; blockOf: number[]; rounds: Round[] } {
  const n = d.next.length, k = d.alphabet.classes.length;
  const inverse: number[][][] = Array.from({ length: k }, () => Array.from({ length: n }, () => []));
  d.next.forEach((row, s) => row.forEach((t, c) => inverse[c]![t]!.push(s)));
  const all = [...Array(n).keys()];
  const blocks: Set<number>[] = [all.filter((s) => d.accept[s]), all.filter((s) => !d.accept[s])].filter((b) => b.length).map((b) => new Set(b));
  const blockOf: number[] = all.map((s) => blocks.findIndex((b) => b.has(s)));
  const work = new Set<string>();
  if (blocks.length === 2) {
    const small = blocks[0]!.size <= blocks[1]!.size ? 0 : 1;
    for (let c = 0; c < k; c++) work.add(`${small}:${c}`);
  }
  const rounds: Round[] = [];
  for (const item of work) {
    work.delete(item);
    const [b, c] = item.split(':').map(Number) as [number, number];
    const splitter = [...blocks[b]!];
    const hits = new Map<number, number[]>();
    for (const t of splitter) for (const s of inverse[c]![t]!) {
      const list = hits.get(blockOf[s]!);
      if (list) list.push(s); else hits.set(blockOf[s]!, [s]);
    }
    for (const [y, inside] of hits) {
      const block = blocks[y]!;
      if (inside.length === block.size) continue;
      const before = [...block], fresh = blocks.length;
      inside.forEach((s) => { block.delete(s); blockOf[s] = fresh; });
      blocks.push(new Set(inside));
      rounds.push({ splitter, cls: c, block: before, parts: [inside.slice().sort((p, q) => p - q), [...block]] });
      for (let e = 0; e < k; e++) {
        if (work.has(`${y}:${e}`) || inside.length <= block.size) work.add(`${fresh}:${e}`);
        else work.add(`${y}:${e}`);
      }
    }
  }
  // Breadth-first numbering from the start.
  const order: number[] = [], number = new Map<number, number>();
  const visit = (b: number): number => {
    let x = number.get(b);
    if (x === undefined) { x = order.length; number.set(b, x); order.push(b); }
    return x;
  };
  visit(blockOf[d.start]!);
  const next: number[][] = [];
  for (let i = 0; i < order.length; i++) {
    const s = blocks[order[i]!]!.values().next().value!;
    next.push(d.next[s]!.map((t) => visit(blockOf[t]!)));
  }
  const members = order.map((b) => [...blocks[b]!].sort((p, q) => p - q));
  return {
    dfa: { alphabet: d.alphabet, start: 0, next, accept: members.map((m) => d.accept[m[0]!]!), labels: members.map((_, i) => String(i)), members },
    blockOf: blockOf.map((b) => number.get(b) ?? -1),
    rounds,
  };
}

export function run(d: Dfa, text: string): number[] {
  const path = [d.start];
  for (const ch of text) path.push(d.next[path[path.length - 1]!]![classOf(d.alphabet, ch.codePointAt(0)!)]!);
  return path;
}
export const accepts = (d: Dfa, text: string): boolean => d.accept[run(d, text).at(-1)!]!;
// States that cannot accept any more; the diagrams leave them out.
export const isDead = (d: Dfa, s: number): boolean => !d.accept[s] && d.next[s]!.every((t) => t === s);
