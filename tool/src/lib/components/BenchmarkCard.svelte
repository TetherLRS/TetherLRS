<script lang="ts">
  import { app } from '$lib/app.svelte';
  import { DURATIONS, FASTEST, RATES } from '$lib/device/benchmark';
  import Hint from './Hint.svelte';
  import Icon from './Icon.svelte';

  // the loopback test on the Test page: the receiver sends back up what came down, the tool counts
  let seconds = $state(10);
  let rate = $state(FASTEST);

  const b = $derived(app.bench);
  const p = $derived(b.result ?? b.progress);
  const pct = $derived(b.running && b.progress ? Math.min(100, (b.progress.elapsedMs / (seconds * 1000)) * 100) : 0);
  const linked = $derived(!!app.version?.rxConnected);
  const canRun = $derived(app.state === 'connected' && linked && !app.version?.onlyRx && !app.newerRadio); // it sets Rx Test
  const others = $derived(app.receivers.filter((r) => r.connected && !r.selected).length > 0);
  const tested = $derived(app.receivers.find((r) => r.selected)?.title);

  const back = $derived(p?.sent ? (p.received / p.sent) * 100 : 0);
  const all = $derived(!p?.lost && back > 99.9);
  const missing = $derived([p?.lost ? `${p.lost} B lost` : '', p?.errors ? `${p.errors} B out of place` : ''].filter(Boolean).join(', '));
  const bps = $derived(b.result?.receivedBps ?? p?.nowBps ?? (p && p.elapsedMs > 500 ? Math.round((p.received / Math.min(p.elapsedMs, seconds * 1000)) * 1000) : undefined)); // the wait for the tail is not feeding time
  const verdict = $derived.by(() => {
    if (!b.result) return undefined;
    if (!b.result.received) return { kind: 'err', icon: 'warning', text: 'Nothing came back: is the receiver still connected?' };
    if (b.result.repeats) return { kind: 'warn', icon: 'warning', text: 'The USB serial adapter got stuck, not the link: unplug it, plug it in and run the test again' };
    if (all) return { kind: 'ok', icon: 'check', text: `Everything came back, ${b.result.errors ? 'with other data in between' : 'in order'}${b.portFull ? ', and the serial port was full: the link may carry more, with a faster Tx Ser Baudrate' : ''}` };
    return { kind: 'warn', icon: 'warning', text: 'Some of it did not come back: try a lower rate, or a faster speed of the link' };
  });
</script>

<section class="card bench">
  <header>
    <h2>Loopback test<Hint text="The tool sends test data, and the receiver sends it back up instead of out of its serial port. The test data cannot be compressed: of telemetry about 3 times as much gets through." /></h2>
    <div class="actions">
      {#if b.running}
        <span class="caption">{pct < 100 ? (rate === FASTEST ? 'Sending as fast as it goes' : `Sending ${rate} B/s`) : 'Waiting for the last of it'}</span>
        <button class="btn" onclick={() => app.stopBenchmark()}>Stop</button>
      {:else}
        {#if !linked}<span class="caption">Needs a connected receiver</span>{/if}
        <select bind:value={rate} disabled={!canRun} aria-label="Bytes a second">
          {#each RATES as r}<option value={r}>{r === FASTEST ? 'as fast as it goes' : `${r} B/s`}</option>{/each}
        </select>
        <select bind:value={seconds} disabled={!canRun} aria-label="For how long">
          {#each DURATIONS as d}<option value={d}>for {d} s</option>{/each}
        </select>
        <button class="btn accent" onclick={() => app.startBenchmark({ seconds, rateBps: rate })} disabled={!canRun}>{tested ? `Test ${tested}` : 'Start'}</button>
      {/if}
    </div>
  </header>
  <p class="caption">How much the link carries: what comes back, what is missing, how fast and in how long.</p>

  {#if others}
    <p class="caption">The other receivers put the test data out of their serial ports meanwhile, and what they send counts as out of place: best with only this one powered.</p>
  {/if}
  {#if b.error}
    <p class="caption err">Loopback test: {b.error}</p>
  {/if}

  {#if p}
    {#if b.running}
      <div class="bar" role="progressbar" aria-valuenow={Math.round(pct)} aria-valuemin="0" aria-valuemax="100"><div style="width: {pct}%"></div></div>
    {:else if verdict}
      <p class="verdict {verdict.kind}"><Icon name={verdict.icon} size={18} /><span>{verdict.text}</span></p>
    {/if}
    <div class="figures">
      <div>
        <span class="caption">Came back</span>
        <span class="figure">{all ? 100 : (Math.floor(back * 10) / 10).toFixed(1)}<small>%</small></span>
        <span class="caption">{p.received} of {p.sent} B{missing ? `, ${missing}` : ''}</span>
      </div>
      <div>
        <span class="caption">Speed</span>
        <span class="figure">{bps ?? '–'}<small>B/s</small></span>
        <span class="caption">down and up at once</span>
      </div>
      <div>
        <span class="caption">Round trip</span>
        <span class="figure">{p.rttMs === undefined ? '–' : Math.round(p.rttMs)}<small>ms</small></span>
        <span class="caption">to the receiver and back</span>
      </div>
    </div>
  {/if}
</section>

<style>
  .bench {
    display: flex;
    flex-direction: column;
    gap: var(--space-3);
    padding: var(--space-4) var(--space-5);
  }
  header,
  .actions {
    display: flex;
    align-items: center;
    gap: var(--space-2) var(--space-3);
    flex-wrap: wrap;
  }
  header {
    justify-content: space-between;
  }
  p {
    margin: 0;
  }
  .bar {
    height: 4px;
    border-radius: 2px;
    background: var(--stroke);
    overflow: hidden;
  }
  .bar div {
    height: 100%;
    background: var(--accent);
    transition: width 0.2s;
  }
  .verdict {
    display: flex;
    align-items: center;
    gap: var(--space-2);
  }
  .verdict.ok :global(svg) {
    color: var(--ok);
  }
  .verdict.warn :global(svg) {
    color: var(--warn);
  }
  .verdict.err :global(svg),
  .err.caption {
    color: var(--err);
  }
  .figures {
    display: grid;
    grid-template-columns: repeat(auto-fit, minmax(180px, 1fr));
    gap: var(--space-3) var(--space-5);
  }
  .figures > div {
    display: flex;
    flex-direction: column;
    gap: 2px;
  }
  .figure {
    font-family: var(--font-display);
    font-size: 24px;
    line-height: 32px;
    font-weight: 600;
    font-variant-numeric: tabular-nums;
  }
  small {
    margin-left: var(--space-1);
    font-size: 14px;
    font-weight: 400;
    color: var(--text-2);
  }
</style>
