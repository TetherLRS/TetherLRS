<script lang="ts">
  import { sessionLines, type SessionRow } from '$lib/device/history';
  import { metricRange, type Metric } from '$lib/link-metrics';

  // one measure over a whole session; the charts of a session stand under each other and share the time under the pointer
  interface Line {
    name: string;
    second?: boolean; // in the second colour
    get: (r: SessionRow) => number | undefined;
  }
  let {
    title, unit, lines, rows, span, lost, at, onat, floor, ceil, least = 20,
  }: {
    title: string;
    unit: string;
    lines: Line[];
    rows: SessionRow[];
    span: [number, number]; // seconds
    lost: [number, number][];
    at?: SessionRow;
    onat: (s: number | undefined) => void;
    floor?: number;
    ceil?: number;
    least?: number; // the smallest range shown
  } = $props();

  const W = 1000;
  const H = 200;
  const range = $derived(
    metricRange({ series: lines.map((l) => ({ name: l.name, values: [floor, ceil, ...rows.map((r) => (r.receivers ? l.get(r) : undefined))] })), floor, ceil, span: least } as unknown as Metric),
  );
  const ticks = $derived([range[1], (range[0] + range[1]) / 2, range[0]]);
  const x = (s: number) => ((s - span[0]) / Math.max(1, span[1] - span[0])) * 100;
  const y = (v: number) => (1 - (v - range[0]) / (range[1] - range[0])) * 100;
  const text = (v: number | undefined) => (v === undefined ? '–' : `${Math.round(v)}`.replace('-', '−'));

  function move(e: PointerEvent) {
    const box = (e.currentTarget as HTMLElement).getBoundingClientRect();
    onat(span[0] + ((e.clientX - box.left) / box.width) * (span[1] - span[0]));
  }
</script>

<section>
  <header>
    <h3>{title}</h3>
    <span class="read">
      {#if at && !at.receivers}
        no link
      {:else if at || lines.length > 1}
        {#each lines as l}<span><span class="swatch" class:second={l.second}></span>{l.name}{#if at}<b>{text(l.get(at))} {unit}</b>{/if}</span>{/each}
      {/if}
    </span>
  </header>
  <div class="plot">
    <div class="axis caption">{#each ticks as t}<span>{text(t)} {unit}</span>{/each}</div>
    <!-- svelte-ignore a11y_no_static_element_interactions -->
    <div class="field" onpointermove={move} onpointerleave={() => onat(undefined)}>
      <svg viewBox="0 0 {W} {H}" preserveAspectRatio="none" aria-hidden="true">
        {#each lost as [a, b]}
          <rect class="lost" x={(x(a) / 100) * W} width={Math.max(2, ((x(b) - x(a)) / 100) * W)} y="0" height={H} />
        {/each}
        {#each ticks as _, i}<line class="grid" x1="0" x2={W} y1={(H * i) / 2} y2={(H * i) / 2} />{/each}
        {#each lines as l}
          {#each sessionLines(rows, l.get, range, span, W, H) as points}<polyline class:second={l.second} {points} />{/each}
        {/each}
      </svg>
      {#if at}
        <div class="cursor" style="left: {x(at.s)}%"></div>
        {#if at.receivers}
          {#each lines as l}
            {@const v = l.get(at)}
            {#if v !== undefined}<div class="dot" class:second={l.second} style="left: {x(at.s)}%; top: {Math.min(100, Math.max(0, y(v)))}%"></div>{/if}
          {/each}
        {/if}
      {/if}
    </div>
  </div>
</section>

<style>
  section {
    display: flex;
    flex-direction: column;
    gap: var(--space-2);
  }
  header {
    display: flex;
    justify-content: space-between;
    align-items: baseline;
    gap: var(--space-4);
  }
  h3 {
    margin: 0;
    font-size: 14px;
    line-height: 20px;
    font-weight: 600;
  }
  .read {
    display: inline-flex;
    gap: var(--space-4);
    font-variant-numeric: tabular-nums;
    white-space: nowrap;
  }
  .read > span {
    display: inline-flex;
    align-items: center;
    gap: var(--space-2);
  }
  b {
    font-weight: 600;
  }
  .swatch {
    width: 8px;
    height: 8px;
    border-radius: 2px;
    background: var(--accent);
  }
  .swatch.second {
    background: var(--series-2);
  }
  .plot {
    display: flex;
    gap: var(--space-3);
    height: 104px;
  }
  .axis {
    display: flex;
    flex-direction: column;
    justify-content: space-between;
    width: 64px;
    flex: none;
    text-align: right;
    margin: -8px 0;
  }
  .field {
    position: relative;
    flex: 1;
    min-width: 0;
    border-left: 1px solid var(--stroke-control);
    border-bottom: 1px solid var(--stroke-control);
    touch-action: pan-y;
  }
  svg {
    display: block;
    width: 100%;
    height: 100%;
  }
  .grid {
    stroke: var(--stroke);
    stroke-width: 1;
    vector-effect: non-scaling-stroke;
  }
  .lost {
    fill: var(--err);
    opacity: 0.14;
  }
  polyline {
    fill: none;
    stroke: var(--accent);
    stroke-width: 1.5;
    stroke-linecap: round;
    stroke-linejoin: round;
    vector-effect: non-scaling-stroke;
  }
  polyline.second {
    stroke: var(--series-2);
  }
  .cursor {
    position: absolute;
    top: 0;
    bottom: 0;
    width: 1px;
    background: var(--stroke-control-bottom);
    pointer-events: none;
  }
  .dot {
    position: absolute;
    width: 8px;
    height: 8px;
    margin: -4px 0 0 -4px;
    border-radius: 50%;
    background: var(--accent);
    box-shadow: 0 0 0 2px var(--surface);
    pointer-events: none;
  }
  .dot.second {
    background: var(--series-2);
  }
</style>
