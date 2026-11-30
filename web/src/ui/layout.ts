// Layered layout of directed graphs: back edges, layers, ordering, coordinates,
// and one smooth curve per edge.
export interface GraphEdge { from: number; to: number; label: string }
export interface GraphNode { width: number; height: number }
export interface Placed { x: number; y: number }
export interface Route { edge: number; path: string; label: Placed; loop: boolean; tip: { x: number; y: number; angle: number } }
export interface Layout { nodes: Placed[]; routes: Route[]; width: number; height: number }

interface Slot { layer: number; node: number; half: number; above: number; below: number; y: number; order: number }

export function layout(nodes: GraphNode[], edges: GraphEdge[], start: number, opts: { gapX?: number; gapY?: number; labelWidth: (s: string) => number }): Layout {
  const gapX = opts.gapX ?? 44, gapY = opts.gapY ?? 20;
  const n = nodes.length;
  const out: number[][] = Array.from({ length: n }, () => []);
  edges.forEach((e, i) => out[e.from]!.push(i));

  // 1. A depth-first search finds the edges that close cycles.
  const state = new Uint8Array(n), back = new Set<number>(), post: number[] = [];
  const visit = (root: number): void => {
    const stack: [number, number][] = [[root, 0]];
    state[root] = 1;
    while (stack.length) {
      const top = stack[stack.length - 1]!, ids = out[top[0]]!;
      if (top[1] === ids.length) { state[top[0]] = 2; post.push(top[0]); stack.pop(); continue; }
      const i = ids[top[1]++]!, t = edges[i]!.to;
      if (state[t] === 1) back.add(i);
      else if (state[t] === 0) { state[t] = 1; stack.push([t, 0]); }
    }
  };
  visit(start);
  for (let i = 0; i < n; i++) if (state[i] === 0) visit(i);

  // 2. Longest-path layers.
  const layer = new Array<number>(n).fill(0);
  for (const v of post.reverse()) for (const i of out[v]!) {
    const e = edges[i]!;
    if (!back.has(i)) layer[e.to] = Math.max(layer[e.to]!, layer[v]! + 1);
  }
  const layers = Math.max(0, ...layer) + 1;

  // 3. Long edges and back edges become chains of slots.
  const slots: Slot[] = nodes.map((v, i) => {
    const loop = edges.some((e) => e.from === i && e.to === i);
    return { layer: layer[i]!, node: i, half: v.width / 2, above: v.height / 2 + (loop ? 30 : 0), below: v.height / 2, y: 0, order: 0 };
  });
  const chains = new Map<number, number[]>();
  edges.forEach((e, i) => {
    if (e.from === e.to) return;
    const chain: number[] = [];
    const dummy = (l: number): void => {
      slots.push({ layer: l, node: -1, half: 0, above: 5, below: 5, y: 0, order: 0 });
      chain.push(slots.length - 1);
    };
    if (back.has(i)) for (let l = layer[e.from]!; l >= layer[e.to]!; l--) dummy(l);
    else for (let l = layer[e.from]! + 1; l < layer[e.to]!; l++) dummy(l);
    chains.set(i, chain);
  });
  const left: number[][] = slots.map(() => []), right: number[][] = slots.map(() => []), near: number[][] = slots.map(() => []);
  const join = (a: number, b: number): void => {
    if (slots[a]!.layer === slots[b]!.layer) { near[a]!.push(b); near[b]!.push(a); return; }
    const [l, r] = slots[a]!.layer < slots[b]!.layer ? [a, b] : [b, a];
    right[l]!.push(r);
    left[r]!.push(l);
  };
  chains.forEach((chain, i) => {
    const all = [edges[i]!.from, ...chain, edges[i]!.to];
    for (let k = 1; k < all.length; k++) join(all[k - 1]!, all[k]!);
  });

  // 4. Barycentre sweeps with adjacent exchanges; the best order is kept.
  const rows: number[][] = Array.from({ length: layers }, () => []);
  slots.forEach((s, i) => rows[s.layer]!.push(i));
  const number = (): void => rows.forEach((r) => r.forEach((s, k) => { slots[s]!.order = k; }));
  const crossings = (): number => {
    let total = 0;
    for (const row of rows) {
      const pairs = row.flatMap((s) => right[s]!.map((t) => [slots[s]!.order, slots[t]!.order] as const));
      for (let a = 0; a < pairs.length; a++) for (let b = a + 1; b < pairs.length; b++)
        if ((pairs[a]![0] - pairs[b]![0]) * (pairs[a]![1] - pairs[b]![1]) < 0) total += 10;
      for (const s of row) for (const t of near[s]!) if (s < t) total += Math.abs(slots[s]!.order - slots[t]!.order) - 1;
    }
    return total;
  };
  number();
  let best = rows.map((r) => [...r]), bestCost = crossings();
  const rounds = slots.length > 400 ? 6 : 24;
  for (let round = 0; round < rounds && bestCost > 0; round++) {
    const down = round % 2 === 0;
    for (let k = 0; k < layers; k++) {
      const row = rows[down ? k : layers - 1 - k]!;
      const value = new Map(row.map((s) => {
        const around = [...(down ? left : right)[s]!, ...near[s]!];
        return [s, around.length ? around.reduce((m, t) => m + slots[t]!.order, 0) / around.length : slots[s]!.order];
      }));
      row.sort((a, b) => value.get(a)! - value.get(b)! || slots[a]!.order - slots[b]!.order);
      row.forEach((s, i) => { slots[s]!.order = i; });
    }
    if (slots.length < 160) for (const row of rows) for (let i = 0; i + 1 < row.length; i++) {
      const before = crossings();
      const swap = (): void => { [row[i], row[i + 1]] = [row[i + 1]!, row[i]!]; number(); };
      swap();
      if (crossings() >= before) swap();
    }
    const cost = crossings();
    if (cost < bestCost) { bestCost = cost; best = rows.map((r) => [...r]); }
  }
  best.forEach((r, i) => { rows[i] = r; });
  number();

  // 5. Heights: every slot wants the mean of its neighbours. Isotonic regression
  // gives the closest positions that respect order and separation.
  const separation = (a: Slot, b: Slot): number => a.below + b.above + (a.node < 0 && b.node < 0 ? Math.max(4, gapY * 0.35) : gapY);
  for (const row of rows) {
    let y = 0;
    row.forEach((s, i) => { if (i) y += separation(slots[row[i - 1]!]!, slots[s]!); slots[s]!.y = y; });
    const middle = y / 2;
    row.forEach((s) => { slots[s]!.y -= middle; });
  }
  for (let round = 0; round < 40; round++) {
    for (let k = 0; k < layers; k++) {
      const row = rows[round % 2 ? layers - 1 - k : k]!;
      let offset = 0;
      const blocks: { sum: number; weight: number; count: number }[] = [], offsets: number[] = [];
      row.forEach((id, i) => {
        const s = slots[id]!;
        if (i) offset += separation(slots[row[i - 1]!]!, s);
        offsets.push(offset);
        const around = [...left[id]!, ...right[id]!];
        let want = 0, w = 0;
        for (const t of around) {
          const straight = s.node < 0 && slots[t]!.node < 0 ? 8 : s.node < 0 || slots[t]!.node < 0 ? 2 : 1;
          want += straight * slots[t]!.y;
          w += straight;
        }
        if (s.node >= 0 && s.node === start) { want += 0; w += 1; }
        blocks.push({ sum: (w ? want / w : s.y) - offset, weight: 1, count: 1 });
        while (blocks.length > 1) {
          const b = blocks[blocks.length - 1]!, a = blocks[blocks.length - 2]!;
          if (a.sum / a.weight <= b.sum / b.weight) break;
          a.sum += b.sum; a.weight += b.weight; a.count += b.count;
          blocks.pop();
        }
      });
      let i = 0;
      for (const b of blocks) for (let c = 0; c < b.count; c++, i++) slots[row[i]!]!.y = b.sum / b.weight + offsets[i]!;
    }
  }

  // 6. Columns are as far apart as their widest label needs.
  const gaps = new Array<number>(layers).fill(gapX);
  edges.forEach((e, i) => {
    if (e.from === e.to || back.has(i)) return;
    const l = layer[e.from]!;
    gaps[l] = Math.max(gaps[l]!, Math.min(150, opts.labelWidth(e.label)) + 34);
  });
  const halves = rows.map((r) => Math.max(0, ...r.map((s) => slots[s]!.half)));
  const columns: number[] = [];
  for (let l = 0; l < layers; l++) columns.push(l === 0 ? halves[0]! : columns[l - 1]! + halves[l - 1]! + gaps[l - 1]! + halves[l]!);
  const top = Math.min(...slots.map((s) => s.y - s.above));
  const point = (i: number): Placed => ({ x: columns[slots[i]!.layer]!, y: slots[i]!.y - top });
  const placed = nodes.map((_, i) => point(i));

  // 7. Curves. They leave and enter nodes at an angle and are horizontal at slots.
  const radius = (i: number, angle: number): Placed => {
    const v = nodes[i]!, p = placed[i]!;
    const rx = v.width / 2, ry = v.height / 2;
    if (v.width === v.height) return { x: p.x + rx * Math.cos(angle), y: p.y + ry * Math.sin(angle) };
    // Stadium: straight top and bottom, round ends.
    const flat = rx - ry, c = Math.cos(angle), s = Math.sin(angle);
    return { x: p.x + Math.sign(c) * flat * Math.min(1, Math.abs(c) * 1.4) + ry * c, y: p.y + ry * s };
  };
  const routes: Route[] = [], boxes: { x: number; y: number; w: number }[] = [];
  const f = (v: number): string => v.toFixed(1);
  edges.forEach((e, i) => {
    if (e.from === e.to) {
      const p = placed[e.from]!, h = 27;
      const round = nodes[e.from]!.width === nodes[e.from]!.height;
      const a = round ? radius(e.from, -Math.PI / 2 - 0.45) : { x: p.x - 9, y: p.y - nodes[e.from]!.height / 2 };
      const b = { x: 2 * p.x - a.x, y: a.y };
      routes.push({
        edge: i, loop: true, path: `M${f(a.x)} ${f(a.y)}C${f(a.x - 13)} ${f(a.y - h)} ${f(b.x + 13)} ${f(b.y - h)} ${f(b.x)} ${f(b.y)}`,
        label: { x: p.x, y: a.y - h - 4 }, tip: { x: b.x, y: b.y, angle: Math.atan2(h, -13) },
      });
      boxes.push({ x: p.x, y: a.y - h, w: opts.labelWidth(e.label) });
      return;
    }
    const chain = chains.get(i)!.map(point), backward = back.has(i);
    const s = placed[e.from]!, t = placed[e.to]!;
    const first = chain[0] ?? t, last = chain[chain.length - 1] ?? s;
    const clamp = (v: number, m: number): number => Math.max(-m, Math.min(m, v));
    let aOut: number, aIn: number;
    if (backward) {
      aOut = first.y < s.y ? -0.9 : 0.9;
      aIn = last.y < t.y ? -Math.PI + 0.9 : Math.PI - 0.9;
    } else {
      aOut = clamp(Math.atan2(first.y - s.y, first.x - s.x) * 1.1, 1.0);
      aIn = Math.PI + clamp(Math.atan2(t.y - last.y, t.x - last.x) * 1.1, 1.0) ;
    }
    const a = radius(e.from, aOut), b = radius(e.to, aIn);
    const dir = backward ? -1 : 1;
    const pts = [a, ...chain, b];
    let d = `M${f(a.x)} ${f(a.y)}`;
    const curves: Placed[][] = [];
    for (let k = 1; k < pts.length; k++) {
      const p = pts[k - 1]!, q = pts[k]!;
      const reach = Math.max(14, Math.abs(q.x - p.x) * 0.42);
      const turn = backward ? Math.min(54, Math.max(16, Math.abs(q.y - p.y) * 0.55)) : reach;
      const c1 = k === 1 ? { x: p.x + Math.cos(aOut) * turn, y: p.y + Math.sin(aOut) * turn } : { x: p.x + dir * reach, y: p.y };
      const c2 = k === pts.length - 1 ? { x: q.x + Math.cos(aIn) * turn, y: q.y + Math.sin(aIn) * turn } : { x: q.x - dir * reach, y: q.y };
      if (backward && k === 1) c2.x = q.x + Math.max(18, turn * 0.8);
      if (backward && k === pts.length - 1) c1.x = p.x - Math.max(18, turn * 0.8);
      curves.push([p, c1, c2, q]);
      d += `C${f(c1.x)} ${f(c1.y)} ${f(c2.x)} ${f(c2.y)} ${f(q.x)} ${f(q.y)}`;
    }
    const lastCurve = curves[curves.length - 1]!;
    const tip = { x: b.x, y: b.y, angle: Math.atan2(b.y - lastCurve[2]!.y, b.x - lastCurve[2]!.x) };
    // The label goes where it collides least with other labels and nodes.
    const w = opts.labelWidth(e.label);
    let chosen: Placed = a, cost = Infinity;
    curves.forEach((c, ci) => {
      for (const u of [0.5, 0.4, 0.6, 0.3, 0.7]) {
        const p = bezier(c, u);
        let x = Math.abs(u - 0.5) * 6 + Math.abs(ci - (curves.length - 1) / 2) * 3;
        for (const o of boxes) x += Math.max(0, 15 - Math.abs(o.y - p.y)) * Math.max(0, (o.w + w) / 2 + 4 - Math.abs(o.x - p.x));
        placed.forEach((v, k) => {
          const dx = nodes[k]!.width / 2 + w / 2 + 2 - Math.abs(v.x - p.x), dy = nodes[k]!.height / 2 + 8 - Math.abs(v.y - p.y);
          if (dx > 0 && dy > 0) x += dx * dy;
        });
        if (x < cost) { cost = x; chosen = p; }
      }
    });
    if (e.label) boxes.push({ x: chosen.x, y: chosen.y, w });
    routes.push({ edge: i, path: d, label: chosen, loop: false, tip });
  });
  const width = columns[layers - 1]! + halves[layers - 1]!;
  const height = Math.max(...slots.map((s) => s.y + s.below)) - top;
  return { nodes: placed, routes, width, height };
}

function bezier(c: Placed[], t: number): Placed {
  const [p, q, r, s] = c as [Placed, Placed, Placed, Placed], u = 1 - t;
  const mix = (a: number, b: number, d: number, e: number): number => u * u * u * a + 3 * u * u * t * b + 3 * u * t * t * d + t * t * t * e;
  return { x: mix(p.x, q.x, r.x, s.x), y: mix(p.y, q.y, r.y, s.y) };
}
