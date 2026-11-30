// A compact parser for the syntax shared with the C++ engine, without anchors.
import { ALL, complement, normalise, union, type Chars, type Range } from './chars.ts';

export type Ast =
  | { kind: 'empty' }
  | { kind: 'chars'; set: Chars; text: string }
  | { kind: 'concat' | 'alt' | 'and'; kids: Ast[] }
  | { kind: 'not'; kid: Ast }
  | { kind: 'group'; kid: Ast; index: number }
  | { kind: 'repeat'; kid: Ast; min: number; max: number };

export class PatternError extends Error {
  offset: number;
  constructor(message: string, offset: number) {
    super(message);
    this.offset = offset;
  }
}

const DIGIT: Chars = [[48, 57]];
const WORD: Chars = [[48, 57], [65, 90], [95, 95], [97, 122]];
const SPACE: Chars = [[9, 13], [32, 32]];

export function parse(source: string): Ast {
  const p = Array.from(source);
  let at = 0, groups = 0, depth = 0;
  const fail = (m: string, where = at): never => { throw new PatternError(m, where); };
  const eat = (s: string): boolean => {
    if (p.slice(at, at + s.length).join('') !== s) return false;
    at += s.length;
    return true;
  };
  const ahead = (s: string): boolean => p.slice(at, at + s.length).join('') === s;
  const chars = (set: Chars, from: number): Ast => ({ kind: 'chars', set, text: p.slice(from, at).join('') });
  const listOf = (kind: 'concat' | 'alt' | 'and', kids: Ast[]): Ast =>
    kids.length === 0 ? { kind: 'empty' } : kids.length === 1 ? kids[0]! : { kind, kids };

  function alternation(): Ast {
    if (++depth > 100) fail('the pattern is nested too deeply');
    const kids = [intersection()];
    while (eat('|')) kids.push(intersection());
    depth--;
    return listOf('alt', kids);
  }
  function intersection(): Ast {
    const kids = [concat()];
    while (eat('&&')) kids.push(concat());
    return listOf('and', kids);
  }
  function concat(): Ast {
    const kids: Ast[] = [];
    while (at < p.length && p[at] !== '|' && p[at] !== ')' && !ahead('&&')) kids.push(repeat(atom()));
    return listOf('concat', kids);
  }
  function quantifier(): [number, number] | undefined {
    if (eat('*')) return [0, Infinity];
    if (eat('+')) return [1, Infinity];
    if (eat('?')) return [0, 1];
    const m = /^\{(\d+)(,(\d*))?\}/.exec(p.slice(at, at + 12).join(''));
    if (!m) return undefined;
    const from = at;
    at += m[0].length;
    const min = Number(m[1]), max = m[2] === undefined ? min : m[3] ? Number(m[3]) : Infinity;
    if (min > max) fail('repeat bounds are out of order', from);
    if (min > 40 || (max !== Infinity && max > 40)) fail('the visualiser draws repeats up to 40', from);
    return [min, max];
  }
  function repeat(kid: Ast): Ast {
    const q = quantifier();
    if (!q) return kid;
    eat('?'); // laziness does not change the language
    const from = at;
    if (quantifier()) fail('a repeat is applied to a repeat; add a group', from);
    return { kind: 'repeat', kid, min: q[0], max: q[1] };
  }
  function atom(): Ast {
    const from = at, c = p[at]!;
    if (c === '(') return group();
    if (c === '[') { const s = klass(); return chars(s, from); }
    if ('*+?'.includes(c)) fail('there is nothing to repeat');
    if (c === '^' || c === '$') fail('anchors are not drawn here; every match is of the whole text');
    at++;
    if (c === '.') return chars(complement([[10, 10]]), from);
    if (c === '\\') { const s = escape(); return chars(s.set, from); }
    const cp = c.codePointAt(0)!;
    return chars([[cp, cp]], from);
  }
  function group(): Ast {
    const from = at++;
    let make: (kid: Ast) => Ast = (kid) => kid;
    if (eat('?~')) make = (kid) => ({ kind: 'not', kid });
    else if (eat('?:')) make = (kid) => kid;
    else if (ahead('?')) fail('this group syntax is not drawn here', from);
    else { const index = ++groups; make = (kid) => ({ kind: 'group', kid, index }); }
    const kid = alternation();
    if (!eat(')')) fail('unbalanced parenthesis', from);
    return make(kid);
  }
  function escape(): { set: Chars; single?: number } {
    const from = at - 1, c = p[at++];
    const one = (n: number): { set: Chars; single: number } => ({ set: [[n, n]], single: n });
    switch (c) {
      case undefined: return fail('incomplete escape', from);
      case 'd': return { set: DIGIT };
      case 'D': return { set: complement(DIGIT) };
      case 'w': return { set: WORD };
      case 'W': return { set: complement(WORD) };
      case 's': return { set: SPACE };
      case 'S': return { set: complement(SPACE) };
      case 'n': return one(10);
      case 't': return one(9);
      case 'r': return one(13);
      default:
        if (/[1-9]/.test(c)) fail('backreferences are not regular', from);
        if (/[A-Za-z0]/.test(c)) fail('unknown escape', from);
        return one(c.codePointAt(0)!);
    }
  }
  function klass(): Chars {
    const from = at++;
    const negate = eat('^');
    const out: Range[] = [];
    let first = true;
    while (first || p[at] !== ']') {
      if (at >= p.length) fail('unterminated character class', from);
      first = false;
      const item = (): { set: Chars; single?: number } => {
        const c = p[at++]!;
        if (c === '\\') return escape();
        const n = c.codePointAt(0)!;
        return { set: [[n, n]], single: n };
      };
      const start = at, lo = item();
      if (lo.single !== undefined && p[at] === '-' && at + 1 < p.length && p[at + 1] !== ']') {
        at++;
        const hi = item();
        if (hi.single === undefined || hi.single < lo.single) fail('invalid range in character class', start);
        out.push([lo.single, hi.single!]);
      } else {
        out.push(...lo.set);
      }
    }
    at++;
    const set = normalise(out);
    return negate ? complement(set) : set;
  }

  const ast = alternation();
  if (at < p.length) fail('unbalanced parenthesis');
  return ast;
}

export function setsOf(ast: Ast, out: Chars[] = []): Chars[] {
  if (ast.kind === 'chars') out.push(ast.set);
  else if ('kids' in ast) ast.kids.forEach((k) => setsOf(k, out));
  else if ('kid' in ast) setsOf(ast.kid, out);
  return out;
}
export const isPlain = (ast: Ast): boolean =>
  ast.kind === 'and' || ast.kind === 'not' ? false
    : 'kids' in ast ? ast.kids.every(isPlain)
      : 'kid' in ast ? isPlain(ast.kid) : true;

export { ALL, union };
