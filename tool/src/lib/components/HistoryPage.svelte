<script lang="ts">
  import { onDestroy, onMount } from 'svelte';
  import { app } from '$lib/app.svelte';
  import { lengthText, lostSpans, rowAt, shownRows, timeMarks, timeText, type Session } from '$lib/device/history';
  import { saveFile } from '$lib/save';
  import HistoryChart from './HistoryChart.svelte';
  import Hint from './Hint.svelte';
  import Icon from './Icon.svelte';

  // the sessions the ground radio has written down, and one of them drawn
  let picked = $state<number | undefined>();
  let at = $state<number | undefined>(); // seconds, under the pointer

  const list = $derived(app.history.list);
  const session = $derived(list.find((f) => f.number === picked));
  const record = $derived(picked === undefined ? undefined : app.history.records[picked]);
  const rows = $derived(record ? shownRows(record.rows) : []);
  const span = $derived<[number, number]>([rows[0]?.s ?? 0, rows[rows.length - 1]?.s ?? 1]);
  const lost = $derived(lostSpans(rows));
  const atRow = $derived(at === undefined ? undefined : rowAt(rows, at));
  const onat = (s: number | undefined) => (at = s);

  async function show(number: number) {
    picked = number;
    at = undefined;
    await app.loadSession(number);
  }

  async function load() {
    await app.loadHistory();
    const next = list.find((f) => f.number === picked) ?? list[0];
    if (next) await show(next.number);
  }

  onMount(load);
  onDestroy(() => (app.history.loading = undefined)); // what is on its way stops

  const worst = (f: Session) => `LQ ${f.lq} % · ${f.rssi} dBm`.replace('-', '−') + (f.losses ? ` · lost ${f.losses}×` : '');
  const busy = $derived(app.state === 'busy');
</script>

<div class="page">
  <section class="card list">
    <header>
      <h2>Sessions<Hint text="The ground radio writes down by itself how the link is, a line a second: signal, link quality, data, power. A session is a time the link was up: it begins when a receiver connects and ends a minute after the link is lost, whatever was done meanwhile. It has a number and no date, as the radio has no clock. With several receivers it tells of the worst of them. Old sessions make room for new ones." /></h2>
      <button class="btn" onclick={load} disabled={busy} title="Ask the radio again"><Icon name="refresh" size={16} />Refresh</button>
    </header>
    {#if !app.connected}
      <p class="caption">Connect a ground radio on the Device page first.</p>
    {:else if app.history.why}
      <p class="caption">{app.history.why}</p>
    {:else if !app.history.asked}
      <p class="caption">Asking the ground radio…</p>
    {:else if !list.length}
      <p class="caption">Nothing yet. The next session is written down by itself, once a receiver was connected for 10 seconds.</p>
    {:else}
      <ul>
        {#each list as f (f.number)}
          <li>
            <button class="item" class:selected={picked === f.number} onclick={() => show(f.number)}>
              <span class="name">Session {f.number}{#if f.now}<span class="now">now</span>{/if}</span>
              <span class="length">{lengthText(f.seconds)}</span>
              <span class="caption worst" title="The worst moment, both ways">{worst(f)}</span>
            </button>
          </li>
        {/each}
      </ul>
    {/if}
  </section>

  {#if picked !== undefined && app.connected}
    <section class="card detail">
      <header>
        <h2>Session {picked}</h2>
        {#if atRow}
          <span class="caption">{timeText(atRow.s)} · {atRow.mode}, {atRow.band}</span>
        {:else if record && session}
          <span class="caption">{lengthText(session.seconds)}, {session.losses === 0 ? 'the link was never lost' : `the link was lost ${session.losses === 1 ? 'once' : `${session.losses} times`}`}</span>
        {/if}
        <button class="btn" onclick={() => record && saveFile(record.csv, `tetherlrs-session-${picked}.csv`, 'text/csv')} disabled={!record}><Icon name="save" size={16} />Save as CSV</button>
      </header>

      {#if record && rows.length}
        <HistoryChart title="Signal" unit="dBm" {rows} {span} {lost} at={atRow} {onat} lines={[{ name: 'Ground', get: (r) => r.rssi }, { name: 'Receiver', second: true, get: (r) => r.rxRssi }]} />
        <HistoryChart title="Link quality" unit="%" floor={0} ceil={100} {rows} {span} {lost} at={atRow} {onat} lines={[{ name: 'Ground', get: (r) => r.lq }, { name: 'Receiver', second: true, get: (r) => r.rxLq }]} />
        <HistoryChart title="Longest time without a frame" unit="ms" floor={0} least={200} {rows} {span} {lost} at={atRow} {onat} lines={[{ name: 'Ground', get: (r) => r.gapMs }]} />
        <HistoryChart title="Data" unit="B/s" floor={0} least={200} {rows} {span} {lost} at={atRow} {onat} lines={[{ name: 'Down', get: (r) => r.down }, { name: 'Up', second: true, get: (r) => r.up }]} />
        <HistoryChart title="Transmit power" unit="dBm" least={10} {rows} {span} {lost} at={atRow} {onat} lines={[{ name: 'Ground', get: (r) => r.dbm }]} />
        <div class="time caption">
          <div>{#each timeMarks(span[0], span[1]) as t}<span style="left: {((t - span[0]) / Math.max(1, span[1] - span[0])) * 100}%">{timeText(t)}</span>{/each}</div>
        </div>
        {#if record.events.length}
          <div class="events">
            <h3>What happened</h3>
            <table>
              <tbody>
                {#each record.events as e}
                  <tr onpointerenter={() => (at = e.s)} onpointerleave={() => (at = undefined)}><td class="when">{timeText(e.s)}</td><td>{e.text}</td></tr>
                {/each}
              </tbody>
            </table>
          </div>
        {/if}
      {:else if app.history.failed === picked}
        <p class="caption">It did not come whole. <button class="btn" onclick={() => show(picked!)}>Try again</button></p>
      {:else}
        <p class="caption">Reading the session from the radio{session && app.history.lines ? `: ${Math.min(99, Math.round((app.history.lines / (session.seconds + (session.now ? 0 : 60))) * 100))} %` : '…'}</p>
        <progress max={session ? session.seconds + (session.now ? 0 : 60) : 1} value={app.history.lines ?? 0}></progress>
      {/if}
    </section>
  {/if}
</div>

<style>
  .page {
    display: grid;
    gap: var(--space-3);
    grid-template-columns: minmax(0, 1fr);
    align-items: start;
    padding-bottom: var(--space-6);
  }
  .card {
    display: flex;
    flex-direction: column;
    gap: var(--space-4);
    padding: var(--space-4) var(--space-5) var(--space-5);
  }
  .list {
    gap: var(--space-3);
    padding: var(--space-4) var(--space-3);
  }
  @container content (min-width: 760px) {
    .page {
      grid-template-columns: 264px minmax(0, 1fr);
    }
    .list ul {
      max-height: calc(100vh - 190px);
    }
  }
  header {
    display: flex;
    align-items: center;
    gap: var(--space-3);
    min-height: 32px;
  }
  header h2 {
    display: inline-flex;
    align-items: center;
  }
  header .btn {
    margin-left: auto;
  }
  .list header,
  .list > p {
    padding: 0 var(--space-2);
  }
  p {
    margin: 0;
  }
  ul {
    list-style: none;
    margin: 0;
    padding: 0;
    display: flex;
    flex-direction: column;
    gap: 2px;
    max-height: 216px;
    overflow-y: auto;
  }
  .item {
    position: relative;
    display: grid;
    grid-template-columns: 1fr auto;
    row-gap: 2px;
    width: 100%;
    padding: var(--space-2) var(--space-3);
    border: none;
    border-radius: var(--r-control);
    background: transparent;
    color: inherit;
    font: inherit;
    text-align: left;
  }
  .item:hover {
    background: var(--hover);
  }
  .item.selected {
    background: var(--selected);
  }
  .item.selected::before {
    content: '';
    position: absolute;
    left: 0;
    top: 14px;
    bottom: 14px;
    width: 3px;
    border-radius: 2px;
    background: var(--accent);
  }
  .now {
    margin-left: var(--space-2);
    padding: 0 6px;
    border-radius: var(--r-control);
    background: var(--ok-bg);
    color: var(--ok);
    font-size: 12px;
  }
  .length {
    font-variant-numeric: tabular-nums;
  }
  .worst {
    grid-column: 1 / -1;
  }
  .time {
    padding-left: calc(64px + var(--space-3));
    margin-top: calc(-1 * var(--space-2));
  }
  .time > div {
    position: relative;
    height: 16px;
  }
  .time span {
    position: absolute;
    transform: translateX(-50%);
  }
  .events {
    border-top: 1px solid var(--stroke);
    padding-top: var(--space-4);
  }
  h3 {
    margin: 0 0 var(--space-2);
    font-size: 14px;
    line-height: 20px;
    font-weight: 600;
  }
  table {
    border-collapse: collapse;
    width: 100%;
  }
  td {
    padding: var(--space-1) var(--space-2);
  }
  tr:hover {
    background: var(--hover);
  }
  .when {
    width: 72px;
    text-align: right;
    font-variant-numeric: tabular-nums;
    color: var(--text-2);
  }
  progress {
    width: 100%;
    accent-color: var(--accent);
  }
</style>
