<script lang="ts">
  import { app } from '$lib/app.svelte';
  import { bandName, busiest, busiestWifi, digitsFor, freeStretch, heardOf, linkOn, mhzOf, trafficOf, WIFI_HALF_MHZ, wifiLeftOut, wifiMHz, type ScanBand } from '$lib/device/scan';
  import Hint from './Hint.svelte';

  // what is on each channel, from the ground radio's own receiver, while the link stands still
  const TOP = -40;
  const BOTTOM = -120;
  const TICKS = [-40, -60, -80, -100, -120];
  const WORDS = { free: 'Free', some: 'Now and then', busy: 'Busy' };
  const SHOWN = { all: 'All', link: "The link's", taken: 'Not free' };

  const scan = $derived(app.scan);
  const linked = $derived(!!app.version?.rxConnected);
  const canRun = $derived(app.state === 'connected' && !app.version?.onlyRx && !app.bench.running && !app.binding);
  const leftOut = $derived(wifiLeftOut(app.param('Bind Phrase')?.text));
  let at = $state<{ band: number; i: number } | undefined>();
  let shown = $state<keyof typeof SHOWN>('all');

  const pct = (dbm: number) => Math.max(0, Math.min(100, ((dbm - BOTTOM) / (TOP - BOTTOM)) * 100));
  const num = (v: number) => `${Math.round(v)}`.replace('-', '−');
  const dbm = (v: number) => `${num(v)} dBm`;
  const share = (b: ScanBand, i: number) => `${Math.round(heardOf(b, i) * 100)} %`;
  const mhz = (b: ScanBand, i: number) => mhzOf(b, i).toFixed(b.stepKHz % 1000 ? 1 : 0);
  const from = (b: ScanBand) => mhzOf(b, 0) - b.stepKHz / 2000;
  const width = (b: ScanBand) => (b.stepKHz * b.usual.length) / 1000;
  const x = (b: ScanBand, m: number) => ((m - from(b)) / width(b)) * 100;
  // round MHz, about six of them
  const marks = (b: ScanBand) => {
    const step = [0.5, 1, 5, 10, 20].find((s) => width(b) / s <= 7) ?? 20;
    const out: number[] = [];
    for (let m = Math.ceil(mhzOf(b, 0) / step) * step; m <= mhzOf(b, b.usual.length - 1); m += step) out.push(m);
    return out;
  };
  const isWide = (b: ScanBand) => b.firstKHz >= 2000000;
  const wifi = (b: ScanBand) =>
    !isWide(b) ? [] : [...new Set([1, 6, 11, leftOut, busiestWifi(b)])].filter((c) => c !== undefined).filter((c) => c !== 13 || leftOut === 13 || busiestWifi(b) === 13);
  const wifiAt = (b: ScanBand, i: number) => (isWide(b) ? [1, 6, 11, 13].find((c) => Math.abs(mhzOf(b, i) - wifiMHz(c)) <= WIFI_HALF_MHZ - 1) : undefined);

  function tiles(b: ScanBand): { name: string; value: string; more: string }[] {
    const all = b.usual.map((_, i) => trafficOf(b, i));
    const count = (t: string) => all.filter((v) => v === t).length;
    const top = busiest(b);
    const quiet = freeStretch(b);
    const on = linkOn(b, scan.link);
    const used = on.map((c, i) => (c ? i : -1)).filter((i) => i >= 0);
    const bad = used.filter((i) => all[i] === 'busy').length;
    const out = [
      { name: 'Free', value: `${count('free')} of ${all.length} channels`, more: `${count('some')} now and then, ${count('busy')} busy` },
      all[top] === 'free'
        ? { name: 'Busiest', value: 'None', more: 'only noise on all of them' }
        : { name: 'Busiest', value: `${mhz(b, top)} MHz`, more: `heard ${share(b, top)} of the time, usually ${dbm(b.usual[top])}${wifiAt(b, top) ? `, on WiFi ${wifiAt(b, top)}` : ''}` },
      quiet
        ? { name: 'Widest free part', value: quiet.from === quiet.to ? `${mhz(b, quiet.from)} MHz` : `${mhz(b, quiet.from)} to ${mhz(b, quiet.to)} MHz`, more: `${quiet.to - quiet.from + 1} channels side by side` }
        : { name: 'Widest free part', value: 'None', more: 'something on every channel' },
    ];
    if (used.length) out.push({ name: 'The link', value: `${used.length} channels`, more: bad ? `${bad} of them busy: it leaves those that lose its frames` : 'none of them busy' });
    return out;
  }

  function advice(b: ScanBand): string {
    if (!isWide(b) || b.passes < 5) return '';
    const busy = busiestWifi(b);
    const now = leftOut ? `The link leaves WiFi channel ${leftOut} out` : 'The link leaves no WiFi channel out';
    if (!busy) return `No WiFi stands out here. ${now}, by the last character of the Bind Phrase.`;
    if (busy === leftOut) return `WiFi channel ${busy} is the busiest here, and the link leaves it out already.`;
    return `WiFi channel ${busy} is the busiest here. ${now}: a Bind Phrase that ends with ${digitsFor(busy).join(' or ')} leaves ${busy} out.`;
  }

  const listed = (b: ScanBand) => {
    const on = linkOn(b, scan.link);
    return b.usual.map((_, i) => ({ i, link: on[i], traffic: trafficOf(b, i) })).filter((c) => shown === 'all' || (shown === 'link' ? c.link : c.traffic !== 'free'));
  };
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
    {@const on = linkOn(b, scan.link)}
    <div class="band">
      <div class="head">
        <h3>{bandName(b)}</h3>
        <span class="caption">{b.usual.length} channels, listened to {b.passes} {b.passes === 1 ? 'time' : 'times'}</span>
      </div>

      <dl class="tiles">
        {#each tiles(b) as t (t.name)}
          <div><dt class="caption">{t.name}</dt><dd>{t.value}</dd><dd class="caption">{t.more}</dd></div>
        {/each}
      </dl>

      <div class="head">
        <span class="legend caption"><span class="swatch free"></span>Free<span class="swatch some"></span>Now and then<span class="swatch busy"></span>Busy<span class="swatch busy most"></span>The loudest</span>
        <span class="read">
          {#if hover !== undefined}
            {mhz(b, hover)} MHz: {WORDS[trafficOf(b, hover)].toLowerCase()}, heard {share(b, hover)} of the time, usually {dbm(b.usual[hover])}, at most {dbm(b.most[hover])}
          {:else}
            <span class="caption">Point at a channel to read it</span>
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
              <div class="col {trafficOf(b, i)}" class:over={hover === i} onmouseenter={() => (at = { band: k, i })}>
                <div class="bar most" style="height: {pct(b.most[i])}%"></div>
                <div class="bar" style="height: {pct(u)}%"></div>
              </div>
            {/each}
          </div>
        </div>
        {#if on.some((c) => c)}
          <div class="unit caption link">Link</div>
          <div class="used" title="The channels the link uses">{#each on as c}<span class:on={c}></span>{/each}</div>
        {/if}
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
      {#if advice(b)}<p>{advice(b)}</p>{/if}

      <div class="head">
        <h3>Channel by channel</h3>
        <div class="seg" role="group" aria-label="Channels shown">
          {#each Object.entries(SHOWN) as [key, text] (key)}
            {#if key !== 'link' || on.some((c) => c)}<button class:on={shown === key} aria-pressed={shown === key} onclick={() => (shown = key as keyof typeof SHOWN)}>{text}</button>{/if}
          {/each}
        </div>
      </div>
      <!-- svelte-ignore a11y_no_noninteractive_tabindex -->
      <div class="list" tabindex="0" role="region" aria-label="{bandName(b)}, channel by channel">
        <table>
          <thead>
            <tr><th class="n">MHz</th><th>State</th><th class="heard">Heard</th><th class="n">Usually</th><th class="n">At most</th>{#if isWide(b)}<th>WiFi</th>{/if}<th>The link</th></tr>
          </thead>
          <tbody>
            {#each listed(b) as c (c.i)}
              <tr class:over={hover === c.i} onmouseenter={() => (at = { band: k, i: c.i })} onmouseleave={() => (at = undefined)}>
                <td class="n">{mhz(b, c.i)}</td>
                <td><span class="state"><span class="swatch {c.traffic}"></span>{WORDS[c.traffic]}</span></td>
                <td class="heard"><span class="meter {c.traffic}"><span style="width: {heardOf(b, c.i) * 100}%"></span></span><span class="share">{share(b, c.i)}</span></td>
                <td class="n">{dbm(b.usual[c.i])}</td>
                <td class="n">{dbm(b.most[c.i])}</td>
                {#if isWide(b)}<td>{wifiAt(b, c.i) ?? ''}</td>{/if}
                <td>{#if c.link}Uses it{c.link.good !== undefined ? `, ${c.link.good} % arrive` : ''}{c.link.swapped ? ', instead of a disturbed one' : ''}{:else if leftOut && isWide(b) && Math.abs(mhzOf(b, c.i) - wifiMHz(leftOut)) <= WIFI_HALF_MHZ}<span class="caption">Leaves it out, WiFi {leftOut}</span>{/if}</td>
              </tr>
            {:else}
              <tr><td colspan={isWide(b) ? 7 : 6} class="caption">None</td></tr>
            {/each}
          </tbody>
        </table>
      </div>
    </div>
  {/each}
</section>

<style>
  .scan {
    display: flex;
    flex-direction: column;
    gap: var(--space-3);
    padding: var(--space-4) var(--space-5) var(--space-5);
    --free: var(--text-3);
    --some: var(--traffic-some);
    --busy: var(--traffic-busy);
  }
  header,
  .actions,
  .head {
    display: flex;
    align-items: center;
    gap: var(--space-3);
    flex-wrap: wrap;
  }
  header,
  .head {
    justify-content: space-between;
  }
  p,
  h3,
  dl,
  dd {
    margin: 0;
  }
  h3 {
    font-size: 14px;
    font-weight: 600;
  }
  .err {
    color: var(--err);
  }
  .band {
    display: flex;
    flex-direction: column;
    gap: var(--space-3);
  }
  .band + .band {
    border-top: 1px solid var(--stroke);
    padding-top: var(--space-4);
  }
  .tiles {
    display: grid;
    grid-template-columns: repeat(auto-fit, minmax(160px, 1fr));
    gap: var(--space-3);
  }
  .tiles div {
    padding: var(--space-3);
    border: 1px solid var(--stroke);
    border-radius: var(--r-control);
    background: var(--surface-strong);
  }
  .tiles dd:not(.caption) {
    font-weight: 600;
    font-size: 16px;
    margin: 2px 0;
  }
  .legend,
  .state {
    display: inline-flex;
    align-items: center;
    gap: var(--space-2);
  }
  .swatch {
    flex: none;
    width: 10px;
    height: 10px;
    border-radius: 2px;
  }
  .legend .swatch:not(:first-child) {
    margin-left: var(--space-2);
  }
  .swatch.free,
  .free .bar,
  .meter.free span {
    background: var(--free);
  }
  .swatch.some,
  .some .bar,
  .meter.some span {
    background: var(--some);
  }
  .swatch.busy,
  .busy .bar,
  .meter.busy span {
    background: var(--busy);
  }
  .swatch.most,
  .bar.most {
    opacity: 0.35;
  }
  .read {
    font-variant-numeric: tabular-nums;
    flex: 1 0 100%;
    min-height: 20px;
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
    height: 220px;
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
  .over {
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
    transition: height 0.2s;
  }
  .used {
    display: flex;
    padding: 17px 0 7px;
  }
  .used span {
    flex: 1;
    height: 6px;
    margin-right: 1px;
    border-radius: 1px;
  }
  .used .on {
    background: var(--accent);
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
    padding-top: 2px;
    text-align: right;
  }
  .unit.link {
    padding-top: 10px;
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
  .seg {
    display: inline-flex;
    border: 1px solid var(--stroke-control);
    border-radius: var(--r-control);
    overflow: hidden;
  }
  .seg button {
    font: inherit;
    color: var(--text);
    background: var(--surface-strong);
    border: none;
    padding: 4px 12px;
  }
  .seg button + button {
    border-left: 1px solid var(--stroke-control);
  }
  .seg button.on {
    background: var(--accent);
    color: var(--on-accent);
  }
  .list {
    max-height: 372px;
    overflow: auto;
    border: 1px solid var(--stroke);
    border-radius: var(--r-control);
  }
  table {
    width: 100%;
    border-collapse: collapse;
    font-variant-numeric: tabular-nums;
  }
  th,
  td {
    padding: 6px var(--space-3);
    text-align: left;
    white-space: nowrap;
  }
  th {
    position: sticky;
    top: 0;
    z-index: 1;
    background: var(--surface-strong);
    box-shadow: inset 0 -1px var(--stroke-control-bottom);
    font-weight: 600;
  }
  td {
    border-top: 1px solid var(--stroke);
  }
  .n {
    text-align: right;
  }
  td.heard {
    min-width: 140px;
  }
  .meter {
    display: inline-block;
    vertical-align: middle;
    width: 72px;
    height: 6px;
    margin-right: var(--space-2);
    border-radius: 3px;
    background: var(--selected);
    overflow: hidden;
  }
  .meter span {
    display: block;
    height: 100%;
  }
  @media (max-width: 720px) {
    .read {
      min-height: 40px;
    }
    .tiles {
      grid-template-columns: 1fr 1fr;
    }
    .meter {
      display: none;
    }
    td.heard {
      min-width: 0;
    }
    th,
    td {
      padding: 6px var(--space-2);
    }
  }
</style>
