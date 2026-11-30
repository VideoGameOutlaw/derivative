// Draws a laid-out graph as SVG and supports panning and zooming.
import { layout, type GraphEdge, type GraphNode } from './layout.ts';

export interface DrawNode { text: string; accept?: boolean; title?: string; kind?: 'leaf' | 'op' }
export interface DrawEdge extends GraphEdge { eps?: boolean }
export interface Picture { nodes: DrawNode[]; edges: DrawEdge[]; start: number; arrows: boolean }

const NS = 'http://www.w3.org/2000/svg';
const ruler = document.createElement('canvas').getContext('2d')!;
function widthOf(s: string, font: string): number {
  ruler.font = font;
  return ruler.measureText(s).width;
}
const MONO = 'ui-monospace, "SF Mono", Menlo, Consolas, monospace';

export class Diagram {
  private svg: SVGSVGElement;
  private nodes: SVGGElement[] = [];
  private edges: { path: SVGPathElement; tip: SVGPathElement; label: SVGTextElement | undefined }[] = [];
  private box = { x: 0, y: 0, w: 100, h: 100 };
  private home = { x: 0, y: 0, w: 100, h: 100 };

  constructor(svg: SVGSVGElement) {
    this.svg = svg;
    const pointers = new Map<number, PointerEvent>();
    svg.addEventListener('pointerdown', (e) => { pointers.set(e.pointerId, e); svg.setPointerCapture(e.pointerId); });
    svg.addEventListener('pointermove', (e) => {
      const old = pointers.get(e.pointerId);
      if (!old) return;
      const scale = this.scale();
      if (pointers.size === 1) {
        this.box.x -= (e.clientX - old.clientX) * scale;
        this.box.y -= (e.clientY - old.clientY) * scale;
        this.view();
      } else {
        const other = [...pointers.values()].find((p) => p.pointerId !== e.pointerId)!;
        const d = (p: PointerEvent): number => Math.hypot(p.clientX - other.clientX, p.clientY - other.clientY);
        this.zoom(d(old) / Math.max(1, d(e)), (e.clientX + other.clientX) / 2, (e.clientY + other.clientY) / 2);
      }
      pointers.set(e.pointerId, e);
    });
    for (const k of ['pointerup', 'pointercancel'] as const) svg.addEventListener(k, (e) => pointers.delete(e.pointerId));
    svg.addEventListener('wheel', (e) => {
      e.preventDefault();
      this.zoom(Math.exp(e.deltaY * 0.0015), e.clientX, e.clientY);
    }, { passive: false });
  }
  private scale(): number {
    const r = this.svg.getBoundingClientRect();
    return Math.max(this.box.w / r.width, this.box.h / r.height);
  }
  private zoom(by: number, cx: number, cy: number): void {
    const k = Math.min(8, Math.max(0.05, (this.box.w * by) / this.home.w)) * this.home.w / this.box.w;
    const r = this.svg.getBoundingClientRect(), s = this.scale();
    const px = this.box.x + this.box.w / 2 + (cx - r.left - r.width / 2) * s;
    const py = this.box.y + this.box.h / 2 + (cy - r.top - r.height / 2) * s;
    this.box = { x: px - (px - this.box.x) * k, y: py - (py - this.box.y) * k, w: this.box.w * k, h: this.box.h * k };
    this.view();
  }
  private view(): void { this.svg.setAttribute('viewBox', `${this.box.x} ${this.box.y} ${this.box.w} ${this.box.h}`); }
  fit(): void { this.box = { ...this.home }; this.view(); }

  draw(p: Picture): void {
    const sizes: GraphNode[] = p.nodes.map((v) => {
      const font = v.kind === 'op' ? 'italic 17px Georgia' : `${v.kind === 'leaf' ? 17 : 13}px ${MONO}`;
      const w = widthOf(v.text, font) + 16;
      return { width: Math.max(34, w), height: 34 };
    });
    const labelWidth = (s: string): number => (s ? widthOf(s, `12.5px ${MONO}`) : 0);
    const gaps = p.arrows ? { gapX: 44, gapY: 20 } : { gapX: 40, gapY: 12 };
    let l = layout(sizes, p.edges, p.start, { labelWidth, ...gaps });
    // Wide, flat graphs are opened up to use the height of the plate.
    const plate = this.svg.getBoundingClientRect();
    const flat = (l.width + 100) / (l.height + 60) / (plate.width / Math.max(1, plate.height - 80));
    if (flat > 1.25) l = layout(sizes, p.edges, p.start, { labelWidth, gapX: gaps.gapX, gapY: Math.min(84, gaps.gapY * flat * 1.2) });
    this.svg.replaceChildren();
    const g = (tag: string, attrs: Record<string, string | number>, parent: Element = this.svg): SVGElement => {
      const e = document.createElementNS(NS, tag);
      for (const [k, v] of Object.entries(attrs)) e.setAttribute(k, String(v));
      parent.append(e);
      return e;
    };
    const lines = g('g', {}), shapes = g('g', {}), words = g('g', {});
    this.edges = [];
    for (const r of l.routes) {
      const e = p.edges[r.edge]!, cls = e.eps ? ' eps' : '';
      const path = g('path', { class: `edge${cls}`, d: r.path }, lines) as SVGPathElement;
      const tip = g('path', {
        class: `tip${cls}`, d: p.arrows ? 'M0 0L-8 3.1L-6.6 0L-8 -3.1Z' : '',
        transform: `translate(${r.tip.x.toFixed(1)} ${r.tip.y.toFixed(1)}) rotate(${((r.tip.angle * 180) / Math.PI).toFixed(1)})`,
      }, lines) as SVGPathElement;
      let label: SVGTextElement | undefined;
      if (e.label) {
        label = g('text', { class: 'label', x: r.label.x.toFixed(1), y: r.label.y.toFixed(1) }, words) as SVGTextElement;
        label.textContent = e.label;
      }
      this.edges[r.edge] = { path, tip, label };
    }
    if (p.arrows) {
      const s = l.nodes[p.start]!, x = s.x - sizes[p.start]!.width / 2;
      g('path', { class: 'start', d: `M${x - 30} ${s.y}L${x - 5} ${s.y}` }, lines);
      g('path', { class: 'tip', d: 'M0 0L-8 3.1L-6.6 0L-8 -3.1Z', transform: `translate(${x} ${s.y})` }, lines);
    }
    this.nodes = p.nodes.map((v, i) => {
      const at = l.nodes[i]!, { width: w, height: h } = sizes[i]!;
      const n = g('g', { class: `node${v.kind ? ` ${v.kind}` : ''}`, transform: `translate(${at.x.toFixed(1)} ${at.y.toFixed(1)})` }, shapes) as SVGGElement;
      g('rect', { x: -w / 2, y: -h / 2, width: w, height: h, rx: v.kind === 'leaf' ? 0 : h / 2 }, n);
      if (v.accept) g('rect', { class: 'ring', x: -w / 2 - 4, y: -h / 2 - 4, width: w + 8, height: h + 8, rx: h / 2 + 4 }, n);
      g('text', {}, n).textContent = v.text;
      if (v.title) g('title', {}, n).textContent = v.title;
      return n;
    });
    const pad = 14;
    const all = [lines, shapes, words].map((x) => (x as SVGGElement).getBBox()).filter((x) => x.width > 0);
    const x0 = Math.min(...all.map((x) => x.x)), y0 = Math.min(...all.map((x) => x.y));
    const width = Math.max(...all.map((x) => x.x + x.width)) - x0, height = Math.max(...all.map((x) => x.y + x.height)) - y0;
    // Small diagrams are not blown up beyond a readable size.
    const maxScale = 1.7;
    const k = Math.max(1, Math.min(plate.width / (width + 2 * pad), plate.height / (height + 2 * pad)) / maxScale);
    const w = (width + 2 * pad) * k, h = (height + 2 * pad) * k;
    this.home = { x: x0 + (width - w) / 2, y: y0 + (height - h) / 2, w, h };
    this.fit();
  }
  highlight(nodes: ReadonlySet<number>, edges: ReadonlySet<number>): void {
    this.nodes.forEach((n, i) => n.classList.toggle('on', nodes.has(i)));
    this.edges.forEach((e, i) => [e.path, e.tip, e.label].forEach((x) => x?.classList.toggle('on', edges.has(i))));
  }
}
