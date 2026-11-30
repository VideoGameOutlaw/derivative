import { alphabet, has, showChar, showChars, type Alphabet } from './engine/chars.ts';
import { closure, derivatives, isDead, minimise, move, run, subset, thompson, TooLarge, type Dfa, type Nfa, type Round } from './engine/automata.ts';
import { isPlain, parse, PatternError, setsOf, type Ast } from './engine/parse.ts';
import { show, Terms, type Term } from './engine/terms.ts';
import { Diagram, type DrawEdge, type DrawNode, type Picture } from './ui/diagram.ts';

type View = 'tree' | 'nfa' | 'subset' | 'derivative' | 'minimal';
interface Model {
  ast: Ast; sigma: Alphabet; terms: Terms; root: Term;
  nfa?: Nfa; subset?: Dfa; derivative?: Dfa; minimal?: Dfa; rounds: Round[]; blockOf: number[]; note: string;
}
const $ = <T extends Element>(id: string): T => document.getElementById(id) as unknown as T;
const patternBox = $<HTMLInputElement>('pattern'), textBox = $<HTMLInputElement>('text');
const diagram = new Diagram($<SVGSVGElement>('diagram'));
const DRAWABLE = 70;

const EXAMPLES: [string, string, string][] = [
  ['ends in abb', '(a|b)*abb', 'ababb'],
  ['multiples of three', '(0|1(01*0)*1)*', '110011'],
  ['third from last', '(a|b)*a(a|b){2}', 'bbabb'],
  ['identifier', '[a-z_]\\w*(\\.[a-z_]\\w*)*', 'std.vec_2'],
  ['no “ab” inside', '(?~.*ab.*)', 'bbaab'],
  ['both a and b', '.*a.*&&.*b.*', 'xbxa'],
  ['catastrophe', '(a*)*b', 'aaaaaa'],
];
const VIEWS: [View, string, string][] = [
  ['tree', 'Syntax tree', 'The pattern as the parser reads it. Positions in the text do not matter here.'],
  ['nfa', 'Thompson NFA', 'One small machine per operator, joined by dashed ε edges. Several states can be active at once.'],
  ['subset', 'Subset construction', 'Each state is a set of NFA states. The dead state is left out.'],
  ['derivative', 'Derivative DFA', 'Each state is an expression: what may still follow. Reading a letter takes its derivative.'],
  ['minimal', 'Minimal DFA', 'Hopcroft’s algorithm merges states that no text can tell apart. Labels list the merged states.'],
];

let model: Model | undefined, view: View = 'derivative', at = 0, timer = 0, picture: Picture | undefined;
let edgeIndex = new Map<string, number>();

function compile(source: string): Model {
  const ast = parse(source), sigma = alphabet(setsOf(ast)), terms = new Terms(), root = terms.from(ast);
  const m: Model = { ast, sigma, terms, root, rounds: [], blockOf: [], note: '' };
  if (isPlain(ast)) m.nfa = thompson(ast);
  try {
    m.derivative = derivatives(terms, root, sigma, 1200);
    if (m.nfa) m.subset = subset(m.nfa, sigma, 1200);
    const r = minimise(m.derivative);
    m.minimal = r.dfa;
    m.rounds = r.rounds;
    m.blockOf = r.blockOf;
  } catch (e) {
    if (!(e instanceof TooLarge)) throw e;
    m.note = `The automaton has ${e.message}; stepping still works.`;
  }
  return m;
}

function treePicture(ast: Ast): Picture {
  const nodes: DrawNode[] = [], edges: DrawEdge[] = [];
  const add = (n: DrawNode): number => nodes.push(n) - 1;
  const walk = (a: Ast): number => {
    const inner = (text: string, kids: Ast[]): number => {
      const id = add({ text, kind: 'op' });
      for (const k of kids) edges.push({ from: id, to: walk(k), label: '' });
      return id;
    };
    switch (a.kind) {
      case 'empty': return add({ text: 'ε', kind: 'leaf' });
      case 'chars': return add({ text: a.text === ' ' ? '␣' : a.text, kind: 'leaf', title: showChars(a.set) });
      case 'concat': return inner('then', a.kids);
      case 'alt': return inner('or', a.kids);
      case 'and': return inner('and', a.kids);
      case 'not': return inner('not', [a.kid]);
      case 'group': return inner(`group ${a.index}`, [a.kid]);
      case 'repeat': {
        const q = a.max === Infinity ? (a.min === 0 ? 'any number' : a.min === 1 ? 'one or more' : `${a.min} or more`)
          : a.min === 0 && a.max === 1 ? 'optional' : a.min === a.max ? `${a.min} times` : `${a.min} to ${a.max}`;
        return inner(q, [a.kid]);
      }
    }
  };
  walk(ast);
  return { nodes, edges, start: 0, arrows: false };
}
function nfaPicture(n: Nfa): Picture {
  return {
    nodes: Array.from({ length: n.size }, (_, i) => ({ text: String(i), accept: i === n.accept })),
    edges: n.edges.map((e) => ({ from: e.from, to: e.to, label: e.set ? (e.text ?? showChars(e.set)).replace(/^ $/, '␣') : '', eps: !e.set })),
    start: n.start, arrows: true,
  };
}
const clip = (s: string, n = 26): string => (s.length > n ? `${s.slice(0, n - 1)}…` : s);

function dfaPicture(d: Dfa, label: (s: number) => string): { picture: Picture; ids: number[] } {
  const alive = d.next.map((_, s) => s).filter((s) => !isDead(d, s) || s === d.start);
  const ids = d.next.map((_, s) => alive.indexOf(s));
  const edges: DrawEdge[] = [];
  for (const s of alive) {
    const byTarget = new Map<number, number[]>();
    d.next[s]!.forEach((t, c) => { if (ids[t]! >= 0) byTarget.set(t, [...(byTarget.get(t) ?? []), c]); });
    for (const [t, cs] of byTarget)
      edges.push({ from: ids[s]!, to: ids[t]!, label: clip(showChars(cs.flatMap((c) => [...d.alphabet.classes[c]!]).sort((a, b) => a[0] - b[0]).reduce<[number, number][]>((m, [lo, hi]) => {
        const last = m[m.length - 1];
        if (last && lo <= last[1] + 1 && !(lo === 0xe000)) last[1] = hi; else if (last && lo === 0xe000 && last[1] === 0xd7ff) last[1] = hi; else m.push([lo, hi]);
        return m;
      }, [])), 18) });
  }
  return {
    picture: { nodes: alive.map((s) => ({ text: label(s), accept: d.accept[s]!, title: d.terms ? show(d.terms[s]!) : `{${d.members[s]!.join(', ')}}` })), edges, start: ids[d.start]!, arrows: true },
    ids,
  };
}

const currentDfa = (): Dfa | undefined => (view === 'subset' ? model?.subset : view === 'derivative' ? model?.derivative : view === 'minimal' ? model?.minimal : undefined);
let ids: number[] = [];

function buildView(): void {
  const caption = $('caption'), legend = $('legend'), svg = $<SVGSVGElement>('diagram');
  caption.textContent = VIEWS.find((v) => v[0] === view)![2];
  picture = undefined;
  legend.textContent = '';
  svg.replaceChildren();
  if (!model) return;
  const d = currentDfa();
  if (view === 'tree') picture = treePicture(model.ast);
  else if (view === 'nfa' && model.nfa) picture = nfaPicture(model.nfa);
  else if (d) {
    // Expressions and sets are shown in the nodes while they stay readable.
    const alive = d.next.filter((_, s) => !isDead(d, s)).length;
    const roomy = alive <= 5 && d.next.every((_, s) => (d.terms ? show(d.terms[s]!).length : 3 * d.members[s]!.length) <= 24 || isDead(d, s));
    const label = (s: number): string => !roomy && view !== 'minimal' ? String(s) : view === 'derivative' ? show(d.terms![s]!)
      : view === 'minimal' ? clip(d.members[s]!.join(' '), 14) : `{${d.members[s]!.join(' ')}}`;
    ({ picture, ids } = dfaPicture(d, label));
  }
  if (!picture) { caption.textContent = model.note || 'This construction is not defined for the pattern.'; return; }
  if (picture.nodes.length > DRAWABLE) {
    caption.textContent = `${picture.nodes.length} states are too many to draw usefully. The table and stepping still work.`;
    picture = undefined;
    return;
  }
  edgeIndex = new Map(picture.edges.map((e, i) => [`${e.from}>${e.to}`, i]));
  legend.textContent = view === 'tree' ? `${picture.nodes.length} nodes` : `${picture.nodes.length} states, ${picture.edges.length} edges`;
  diagram.draw(picture);
}

function update(): void {
  const text = Array.from(textBox.value);
  at = Math.min(at, text.length);
  const tape = $('tape');
  tape.replaceChildren(...text.map((ch, i) => {
    const cell = document.createElement('i');
    cell.textContent = showChar(ch.codePointAt(0)!);
    cell.className = `${i < at ? 'read' : ''} ${i === at ? 'now' : ''}`;
    cell.onclick = () => { stop(); at = i + 1; update(); };
    return cell;
  }));
  const steps = $('steps'), verdict = $('verdict');
  steps.replaceChildren();
  verdict.textContent = '';
  if (!model) { $('detail').replaceChildren(); return; }
  // Derivatives so far.
  let t = model.root;
  const row = (head: string, term: Term, now: boolean): void => {
    const li = document.createElement('li'), a = document.createElement('span'), b = document.createElement('span');
    a.textContent = head;
    b.textContent = clip(show(term), 220);
    li.append(a, b);
    if (now) li.className = 'now';
    steps.append(li);
  };
  row('r', t, at === 0);
  for (let i = 0; i < at; i++) {
    t = model.terms.derive(t, text[i]!.codePointAt(0)!);
    row(`∂ ${showChar(text[i]!.codePointAt(0)!)}`, t, i === at - 1);
  }
  steps.scrollTop = steps.scrollHeight;
  const dead = t === model.terms.none;
  verdict.textContent = t.nullable ? 'matches so far' : dead ? 'cannot match' : 'not yet';
  if (at === text.length) verdict.textContent = t.nullable ? 'match' : 'no match';
  verdict.className = t.nullable ? 'yes' : '';

  const nodes = new Set<number>(), edges = new Set<number>();
  const d = currentDfa();
  if (view === 'nfa' && model.nfa) {
    const n = model.nfa;
    let set = closure(n, [n.start]);
    for (let i = 0; i < at; i++) {
      const c = text[i]!.codePointAt(0)!;
      if (i === at - 1) n.edges.forEach((e, k) => { if (e.set && set.includes(e.from) && has(e.set, c)) edges.add(k); });
      set = move(n, set, c);
    }
    set.forEach((s) => nodes.add(s));
  } else if (d && picture) {
    const path = run(d, text.slice(0, at).join(''));
    const now = path[path.length - 1]!, before = path[path.length - 2];
    nodes.add(ids[now]!);
    if (before !== undefined) edges.add(edgeIndex.get(`${ids[before]}>${ids[now]}`) ?? -1);
  }
  if (picture) diagram.highlight(nodes, edges);
  detail(text);
}

function table(head: string[], rows: { cells: string[]; on: boolean }[]): HTMLTableElement {
  const t = document.createElement('table');
  const tr = t.insertRow();
  for (const h of head) { const th = document.createElement('th'); th.textContent = h; tr.append(th); }
  for (const r of rows) {
    const line = t.insertRow();
    line.className = r.on ? 'on' : '';
    for (const c of r.cells) line.insertCell().textContent = c;
  }
  return t;
}
function detail(text: string[]): void {
  const box = $('detail');
  box.replaceChildren();
  const m = model!, d = currentDfa();
  if (view === 'minimal' && m.minimal) {
    const p = document.createElement('p');
    p.textContent = `${m.derivative!.next.length} derivative states become ${m.minimal.next.length}, counting the dead state. ` +
      (m.rounds.length ? `Hopcroft needed ${m.rounds.length} split${m.rounds.length > 1 ? 's' : ''} after separating accepting states:` : 'Separating accepting states was enough.');
    box.append(p);
    const set = (s: number[]): string => clip(`{${s.join(' ')}}`, 30);
    if (m.rounds.length) box.append(table(['block', 'reading', 'into', 'becomes'], m.rounds.slice(0, 60).map((r) => ({
      cells: [set(r.block), clip(showChars(m.sigma.classes[r.cls]!), 16), set(r.splitter), `${set(r.parts[0])} and ${set(r.parts[1])}`], on: false }))));
  } else if (d) {
    const path = run(d, text.slice(0, at).join('')), now = path[path.length - 1];
    const heads = d.alphabet.classes.map((c) => clip(showChars(c), 14));
    box.append(table(['state', view === 'derivative' ? 'expression' : 'NFA states', ...heads, 'accepts'], d.next.slice(0, 120).map((r, s) => ({
      cells: [String(s), clip(d.terms ? show(d.terms[s]!) : `{${d.members[s]!.join(' ')}}`, 34), ...r.map(String), d.accept[s] ? 'yes' : ''], on: s === now }))));
    box.querySelector('tr.on')?.scrollIntoView({ block: 'nearest' });
  } else if (view === 'nfa' && m.nfa) {
    const p = document.createElement('p');
    const eps = m.nfa.edges.filter((e) => !e.set).length;
    p.textContent = `${m.nfa.size} states, ${m.nfa.edges.length - eps} letter edges and ${eps} ε edges. A step costs time proportional to this size, whatever the pattern, so matching is linear in the text.`;
    box.append(p);
  } else {
    const p = document.createElement('p');
    p.textContent = `The pattern distinguishes ${m.sigma.classes.length} classes of code points. All letters in one class behave alike, so the automata need one column per class: `;
    const code = document.createElement('code');
    code.textContent = m.sigma.classes.map((c) => clip(showChars(c), 18)).join('   ');
    box.append(p, code);
  }
}

function rebuild(): void {
  const message = $('message');
  try {
    model = compile(patternBox.value);
    message.className = '';
    const bits = [model.nfa ? `${model.nfa.size} NFA states` : 'no NFA: uses “and” or “not”'];
    if (model.derivative) bits.push(`${model.derivative.next.length} derivatives`);
    if (model.minimal) bits.push(`${model.minimal.next.length} minimal`);
    message.textContent = model.note || bits.join(' · ');
    patternBox.setAttribute('aria-invalid', 'false');
  } catch (e) {
    if (!(e instanceof PatternError)) throw e;
    model = undefined;
    message.className = 'error';
    message.textContent = `${e.message}, at character ${e.offset + 1}`;
    patternBox.setAttribute('aria-invalid', 'true');
  }
  if (model && ((view === 'nfa' && !model.nfa) || (view === 'subset' && !model.subset))) view = 'derivative';
  renderTabs();
  for (const b of $('examples').children) b.setAttribute('aria-pressed', String((b as HTMLElement).dataset['p'] === patternBox.value));
  history.replaceState(null, '', `#${new URLSearchParams({ p: patternBox.value, t: textBox.value, v: view })}`);
  buildView();
  update();
}
function renderTabs(): void {
  const count: Record<View, number | undefined> = { tree: undefined, nfa: model?.nfa?.size, subset: model?.subset?.next.length, derivative: model?.derivative?.next.length, minimal: model?.minimal?.next.length };
  $('tabs').replaceChildren(...VIEWS.map(([id, name]) => {
    const b = document.createElement('button');
    b.textContent = name;
    if (count[id] !== undefined) { const s = document.createElement('sup'); s.textContent = String(count[id]); b.append(s); }
    b.role = 'tab';
    b.ariaSelected = String(id === view);
    b.disabled = !!model && id !== 'tree' && count[id] === undefined;
    b.onclick = () => { view = id; rebuild(); };
    return b;
  }));
  const tabs = $<HTMLElement>('tabs'), chosen = tabs.querySelector<HTMLElement>('[aria-selected="true"]');
  if (chosen) tabs.scrollLeft = chosen.offsetLeft - tabs.offsetLeft - 24;
}
function stop(): void {
  clearInterval(timer);
  timer = 0;
  $('play').textContent = 'Play';
}
function step(by: number): void {
  at = Math.max(0, Math.min(Array.from(textBox.value).length, at + by));
  update();
}
$<HTMLButtonElement>('play').onclick = () => {
  if (timer) return stop();
  if (at >= Array.from(textBox.value).length) { at = 0; update(); }
  $('play').textContent = 'Pause';
  timer = window.setInterval(() => {
    step(1);
    if (at >= Array.from(textBox.value).length) stop();
  }, 650);
};
$<HTMLButtonElement>('next').onclick = () => { stop(); step(1); };
$<HTMLButtonElement>('prev').onclick = () => { stop(); step(-1); };
$<HTMLButtonElement>('reset').onclick = () => { stop(); at = 0; update(); };
$<HTMLButtonElement>('fit').onclick = () => diagram.fit();
patternBox.oninput = () => { stop(); rebuild(); };
textBox.oninput = () => { stop(); at = Array.from(textBox.value).length; rebuild(); };
window.addEventListener('resize', () => { if (picture) { diagram.draw(picture); update(); } });
window.addEventListener('keydown', (e) => {
  if (e.target instanceof HTMLInputElement) return;
  if (e.key === 'ArrowRight') step(1);
  if (e.key === 'ArrowLeft') step(-1);
});
$('examples').replaceChildren(...EXAMPLES.map(([name, p, t]) => {
  const b = document.createElement('button');
  b.textContent = name;
  b.dataset['p'] = p;
  b.onclick = () => { stop(); patternBox.value = p; textBox.value = t; at = Math.min(3, t.length); rebuild(); };
  return b;
}));
const saved = new URLSearchParams(location.hash.slice(1));
patternBox.value = saved.get('p') ?? EXAMPLES[0]![1];
textBox.value = saved.get('t') ?? EXAMPLES[0]![2];
const wanted = VIEWS.find((v) => v[0] === saved.get('v'));
if (wanted) view = wanted[0];
at = Math.min(3, textBox.value.length);
rebuild();
