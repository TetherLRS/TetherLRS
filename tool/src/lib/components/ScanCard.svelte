<script lang="ts">
  import { app } from '$lib/app.svelte';
  import { bandName, busiestWifi, digitsFor, mhzOf, WIFI_HALF_MHZ, wifiLeftOut, wifiMHz, type ScanBand } from '$lib/device/scan';
  import Hint from './Hint.svelte';

  // how loud it is on each channel, from the ground radio's own receiver, while the link stands still
  const TOP = -40;
  const BOTTOM = -120;
  const TICKS = [-40, -60, -80, -100, -120];

  const scan = $derived(app.scan);
  const linked = $derived(!!app.version?.rxConnected);
  const canRun = $derived(app.state === 'connected' && !app.version?.onlyRx && !app.bench.running && !app.binding);
  const leftOut = $derived(wifiLeftOut(app.param('Bind Phrase')?.text));
  let at = $state<{ band: number; i: number } | undefined>();

  const pct = (dbm: number) => Math.max(0, Math.min(100, ((dbm - BOTTOM) / (TOP - BOTTOM)) * 100));
  const dbm = (v: number) => `${Math.round(v)} dBm`.replace('-', '−');
  const from = (b: ScanBand) => mhzOf(b, 0) - b.stepKHz / 2000;
  const width = (b: ScanBand) => (b.stepKHz * b.usual.length) / 1000;
  const x = (b: ScanBand, mhz: number) => ((mhz - from(b)) / width(b)) * 100;
  // round MHz, about six of them
  const marks = (b: ScanBand) => {
    const step = [0.5, 1, 5, 10, 20].find((s) => width(b) / s <= 7) ?? 20;
    const out: number[] = [];
    for (let m = Math.ceil(mhzOf(b, 0) / step) * step; m <= mhzOf(b, b.usual.length - 1); m += step) out.push(m);
    return out;
  };
  const wifi = (b: ScanBand) =>
    b.firstKHz < 2000000 ? [] : [...new Set([1, 6, 11, leftOut, busiestWifi(b)])].filter((c) => c !== undefined).filter((c) => c !== 13 || leftOut === 13 || busiestWifi(b) === 13);

  function advice(b: ScanBand): string {
    if (b.firstKHz < 2000000 || b.passes < 5) return '';
    const busy = busiestWifi(b);
    const now = leftOut ? `The link leaves WiFi channel ${leftOut} out` : 'The link leaves no WiFi channel out';
    if (!busy) return `No WiFi stands out here. ${now}, by the last character of the Bind Phrase.`;
    if (busy === leftOut) return `WiFi channel ${busy} is the busiest here, and the link leaves it out already.`;
    return `WiFi channel ${busy} is the busiest here. ${now}: a Bind Phrase that ends with ${digitsFor(busy).join(' or ')} leaves ${busy} out.`;
  }
</script>

<section class="card scan">
  <header>
    <h2>Channel scan<Hint text="The ground radio stops the link and listens on each channel of its band. It shows what else is on the air where it stands: WiFi, other links, noise. The receiver connects again when the scan ends, by itself after a minute." /></h2>
    <div class="actions">
      {#if scan.ending}
        <span class="caption">The link starts again…</span>
      {:else if scan.running}
        <span class="caption">Listening, the link stands still</span>
        <button class="btn" onclick={() => app.stopScan()}>Stop</button>
      {:else}
        {#if linked}<span class="caption">Not while you need the link: it stops meanwhile</span>{/if}
        <button class="btn accent" onclick={() => app.startScan()} disabled={!canRun}>{linked ? 'Stop the link and scan' : 'Scan'}</button>
      {/if}
    </div>
  </header>

  {#if scan.error}
    <p class="caption err">Channel scan: {scan.error}</p>
  {/if}

  {#each scan.bands as b, k (b.firstKHz)}
    {@const hover = at?.band === k ? at.i : undefined}
    <div class="band">
      <div class="head">
        <span class="name">{bandName(b)}</span>
        <span class="legend caption"><span class="swatch"></span>usually<span class="swatch most"></span>at most</span>
        <span class="read">
          {#if hover !== undefined}
            {mhzOf(b, hover).toFixed(b.stepKHz % 1000 ? 1 : 0)} MHz: usually {dbm(b.usual[hover])}, at most {dbm(b.most[hover])}
          {/if}
        </span>
      </div>
      <div class="plot">
        <div class="axis caption">{#each TICKS as t}<span>{dbm(t)}</span>{/each}</div>
        <div class="field">
          {#each TICKS as t}<div class="grid" style="bottom: {pct(t)}%"></div>{/each}
          <!-- svelte-ignore a11y_no_static_element_interactions -->
          <div class="bars" onmouseleave={() => (at = undefined)}>
            {#each b.usual as u, i}
              <!-- svelte-ignore a11y_no_static_element_interactions -->
              <div class="col" class:over={hover === i} onmouseenter={() => (at = { band: k, i })}>
                <div class="bar most" style="height: {pct(b.most[i])}%"></div>
                <div class="bar" style="height: {pct(u)}%"></div>
              </div>
            {/each}
          </div>
        </div>
        <div class="unit caption">MHz</div>
        <div class="mhz caption">{#each marks(b) as m}<span style="left: {x(b, m)}%">{m}</span>{/each}</div>
        {#if wifi(b).length}
          <div class="wifi caption" class:two={wifi(b).includes(13)}>
            {#each wifi(b) as c}
              <span class:low={c === 13} class:out={c === leftOut} style="left: {Math.max(0, x(b, wifiMHz(c) - WIFI_HALF_MHZ))}%; right: {Math.max(0, 100 - x(b, wifiMHz(c) + WIFI_HALF_MHZ))}%">WiFi {c}{c === leftOut ? ', left out' : ''}</span>
            {/each}
          </div>
        {/if}
      </div>
      {#if advice(b)}<p class="caption">{advice(b)}</p>{/if}
    </div>
  {/each}
</section>

<style>
  .scan {
    display: flex;
    flex-direction: column;
    gap: var(--space-3);
    padding: var(--space-4) var(--space-5);
  }
  header,
  .actions,
  .head {
    display: flex;
    align-items: center;
    gap: var(--space-3);
    flex-wrap: wrap;
  }
  header {
    justify-content: space-between;
  }
  p {
    margin: 0;
  }
  .err {
    color: var(--err);
  }
  .band {
    display: flex;
    flex-direction: column;
    gap: var(--space-2);
  }
  .name {
    font-weight: 600;
  }
  .legend {
    display: inline-flex;
    align-items: center;
    gap: var(--space-2);
  }
  .swatch {
    width: 8px;
    height: 8px;
    border-radius: 2px;
    background: var(--accent);
  }
  .swatch.most {
    margin-left: var(--space-2);
  }
  .most {
    opacity: 0.35;
  }
  .read {
    margin-left: auto;
    font-variant-numeric: tabular-nums;
  }
  .plot {
    display: grid;
    grid-template-columns: 64px minmax(0, 1fr);
    column-gap: var(--space-3);
  }
  .axis {
    display: flex;
    flex-direction: column;
    justify-content: space-between;
    text-align: right;
    margin: -8px 0;
  }
  .field {
    position: relative;
    height: 200px;
    border-left: 1px solid var(--stroke-control);
    border-bottom: 1px solid var(--stroke-control);
  }
  .grid {
    position: absolute;
    left: 0;
    right: 0;
    border-top: 1px solid var(--stroke);
  }
  .bars {
    position: absolute;
    inset: 0;
    display: flex;
  }
  .col {
    position: relative;
    flex: 1;
    min-width: 0;
  }
  .col.over {
    background: var(--hover);
  }
  .bar {
    position: absolute;
    left: 0;
    right: 1px;
    bottom: 0;
    max-width: 24px;
    margin: 0 auto;
    border-radius: 2px 2px 0 0;
    background: var(--accent);
    transition: height 0.2s;
  }
  .mhz,
  .wifi {
    grid-column: 2;
    position: relative;
    height: 20px;
  }
  .mhz span {
    position: absolute;
    top: 4px;
    transform: translateX(-50%);
  }
  .unit {
    padding-top: 4px;
    text-align: right;
  }
  .wifi {
    height: 24px;
  }
  .wifi.two {
    height: 44px;
  }
  .wifi span {
    position: absolute;
    top: 4px;
    overflow: hidden;
    text-align: center;
    text-overflow: ellipsis;
    white-space: nowrap;
    border-top: 2px solid var(--stroke-control-bottom);
    padding-top: 1px;
  }
  .wifi span.low {
    top: 24px;
  }
  .wifi span.out {
    border-top-style: dashed;
  }
</style>
