import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { test } from 'node:test';
import { alphabet } from '../src/engine/chars.ts';
import { accepts, closure, derivatives, minimise, move, subset, thompson } from '../src/engine/automata.ts';
import { isPlain, parse, PatternError, setsOf } from '../src/engine/parse.ts';
import { show, Terms } from '../src/engine/terms.ts';
import { layout } from '../src/ui/layout.ts';

interface Entry { pattern: string; states: number; yes: string[]; no: string[] }
const corpus = JSON.parse(readFileSync(new URL('./corpus.json', import.meta.url), 'utf8')) as Entry[];

test('every engine agrees with the C++ corpus', () => {
  let texts = 0, sizes = 0, plain = 0;
  for (const e of corpus) {
    const ast = parse(e.pattern), terms = new Terms(), root = terms.from(ast), sigma = alphabet(setsOf(ast));
    const d = derivatives(terms, root, sigma, 5000), m = minimise(d).dfa;
    const nfa = isPlain(ast) ? thompson(ast) : undefined;
    const s = nfa && subset(nfa, sigma, 5000);
    if (s) {
      plain++;
      assert.equal(minimise(s).dfa.next.length, m.next.length, `minimal sizes of ${e.pattern}`);
    }
    if (e.states >= 0) {
      sizes++;
      assert.equal(m.next.length, e.states, `states of ${e.pattern}`);
    }
    for (const [list, want] of [[e.yes, true], [e.no, false]] as const) for (const t of list) {
      texts++;
      const at = `${e.pattern} on ${JSON.stringify(t)}`;
      assert.equal(terms.matches(root, t), want, `derivative ${at}`);
      assert.equal(accepts(d, t), want, `derivative automaton ${at}`);
      assert.equal(accepts(m, t), want, `minimal ${at}`);
      if (!nfa || !s) continue;
      let set = closure(nfa, [nfa.start]);
      for (const ch of t) set = move(nfa, set, ch.codePointAt(0)!);
      assert.equal(set.includes(nfa.accept), want, `nfa ${at}`);
      assert.equal(accepts(s, t), want, `subset ${at}`);
    }
  }
  assert.ok(corpus.length >= 500 && texts > 10000 && sizes > 100 && plain > 300, `${corpus.length} ${texts} ${sizes} ${plain}`);
  console.log(`${corpus.length} patterns, ${texts} texts, ${sizes} minimal sizes`);
});

test('known automata', () => {
  const size = (p: string): number => {
    const ast = parse(p), t = new Terms();
    return minimise(derivatives(t, t.from(ast), alphabet(setsOf(ast)))).dfa.next.length;
  };
  for (let n = 0; n < 6; n++) assert.equal(size(`(a|b)*a(a|b){${n}}`), 2 ** (n + 1) + 1);
  assert.equal(size('(0|1(01*0)*1)*'), 4);
  assert.equal(size('(?~(?~a))'), 3);
  assert.equal(size('a&&b'), 1);
});

test('derivatives print as expected', () => {
  const t = new Terms(), r = t.from(parse('(ab|a)*c')), d = t.derive(r, 97);
  assert.equal(show(r), '(a | ab)*c');
  assert.equal(show(d), '(ε | b)(a | ab)*c');
  assert.equal(show(t.derive(r, 99)), 'ε');
  assert.equal(show(t.derive(r, 98)), '∅');
});

test('errors carry an offset', () => {
  for (const [p, at] of [['a(b', 1], ['a**', 2], ['[b-a]', 1], ['ab)', 2], ['x\\1', 1]] as const)
    assert.throws(() => parse(p), (e) => e instanceof PatternError && e.offset === at, p);
});

test('layout keeps nodes apart and edges forward', () => {
  for (const e of corpus.slice(0, 200)) {
    const ast = parse(e.pattern);
    if (!isPlain(ast)) continue;
    const n = thompson(ast);
    if (n.size > 60) continue;
    const l = layout(Array.from({ length: n.size }, () => ({ width: 30, height: 30 })), n.edges.map((x) => ({ from: x.from, to: x.to, label: x.text ?? '' })), n.start, { labelWidth: (s) => s.length * 7 });
    assert.equal(l.routes.length, n.edges.length);
    l.nodes.forEach((p, i) => l.nodes.forEach((q, j) => { if (i < j) assert.ok(Math.hypot(p.x - q.x, p.y - q.y) > 36, `${e.pattern}: ${i} ${j}`); }));
    for (const r of l.routes) assert.ok(!/NaN|Infinity/.test(r.path));
  }
});
