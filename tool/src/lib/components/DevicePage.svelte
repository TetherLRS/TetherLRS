<script lang="ts" module>
  let autoChecked = false; // ports are asked once per start; the refresh button asks again
</script>

<script lang="ts">
  import { BANDS, modeName, SCHEMES } from '$lib/device/cli-parse';
  import ReceiverCards from './ReceiverCards.svelte';
  import { onDestroy, onMount } from 'svelte';
  import { app, statsPage } from '$lib/app.svelte';
  import { forget, hasWebSerial, isDesktop, listPorts, probeable, rememberRx, rememberTx, requestPort, watchPorts, type PortEntry } from '$lib/serial/ports';
  import { recogniseRadio } from '$lib/device/identify';
  import { sleep } from '$lib/device/link';
  import { linkMetrics } from '$lib/link-metrics';
  import LinkGraph from './LinkGraph.svelte';
  import LinkTiles from './LinkTiles.svelte';
  import { FAST_BAUDS, TX_BAUDS } from '$lib/device/tx';
  import Icon from './Icon.svelte';
  import PortList from './PortList.svelte';

  let ports = $state<PortEntry[]>([]);
  let selected = $state('');
  let checking = $state(new Set<string>()); // the ports being asked
  let probing = $state(false);

  async function list() {
    ports = await listPorts();
    if (!ports.some((p) => p.key === selected)) selected = ports[0]?.key ?? ''; // a known Tx sorts first
  }

  // asks the adapters whether a TetherLRS radio is there, all at once (each port is its own conversation); the found ones
  // go to the top as soon as they answer, a Tx with its name, a receiver as one
  async function recognise(only?: Set<string>) {
    if (probing || app.state !== 'idle') return;
    probing = true;
    const todo = ports.filter((x) => probeable(x) && (!only || only.has(x.key)));
    checking = new Set(todo.map((p) => p.key));
    const found = await Promise.all(
      todo.map(async (p) => {
        // a port that never answers must not hold up the others
        const id = await Promise.race([recogniseRadio(p.key, p.port, p.known?.baud).catch(() => undefined), sleep(15000).then(() => undefined)]);
        if (id?.role === 'Tx') rememberTx(p, id.txName, id.baud);
        else if (id?.role === 'Rx') rememberRx(p, p.receiver?.name); // the board, if the Firmware page read it
        else forget(p);
        checking.delete(p.key);
        checking = new Set(checking);
        await list();
        return id?.role === 'Tx' ? p.key : undefined;
      }),
    );
    probing = false;
    await list();
    const first = found.find(Boolean);
    if (first && !ports.find((p) => p.key === selected && p.kind === 'tlrs')) selected = first;
  }

  async function refresh() {
    await list();
    await recognise();
  }

  async function add() {
    const port = await requestPort();
    await refresh();
    if (port) selected = ports.find((x) => x.port === port)?.key ?? selected;
  }

  const current = $derived(ports.find((p) => p.key === selected));

  async function connect() {
    const entry = ports.find((p) => p.key === selected);
    if (entry) await app.connect(entry);
  }

  // a radio plugged in or pulled out: the list follows, and only a new port is asked
  async function portsChanged() {
    const before = new Set(ports.map((p) => p.key));
    await list();
    const fresh = new Set(ports.filter((p) => !before.has(p.key)).map((p) => p.key));
    if (fresh.size) await recognise(fresh);
  }

  let unwatch = () => {};
  onMount(async () => {
    unwatch = watchPorts(() => void portsChanged());
    await list();
    if (!autoChecked) {
      autoChecked = true;
      await recognise();
    }
  });
  onDestroy(() => unwatch());

  const region = $derived(app.param('Region')?.text);
  const last = $derived(app.stats.findLast((s) => s !== undefined));
  const lanes = $derived(last?.lanes === 2 ? ', two lanes' : last?.lanes === 1 ? ', one frame on both radios' : '');
  const runs = $derived(last?.scheme !== undefined ? `${SCHEMES[last.scheme] ?? '?'}${lanes}` : app.param('Radio Scheme')?.text);
  // Mode = auto: the mode in use beside it, from the stream, and with RF Band 2 the band in use
  const inUse = $derived(
    app.param('Mode')?.text.toLowerCase() === 'auto' && last?.mode !== undefined
      ? ` (${modeName(last.mode, app.version?.txVersion)}${last.band !== undefined ? `, ${BANDS[last.band] ?? last.band}` : ''})`
      : '',
  );
  const modeText = $derived(`${app.param('Mode')?.text ?? '–'}${inUse}`);
  const band2 = $derived(app.param('RF Band 2')?.text);
  const bandsText = $derived(`${app.param('RF Band')?.text ?? '–'}${band2 && band2 !== 'off' ? ` and ${band2}` : ''}`);

  // the link at a glance, live while this page is open; a measure opens large on the Link page
  const live = $derived(app.connected && app.state === 'connected' && !app.version?.onlyRx && !app.binding); // a receiver alone has no link
  $effect(() => {
    if (live && app.page === 'device' && !app.streaming) void app.startStats();
  });
  onDestroy(() => {
    if (!statsPage(app.page)) void app.stopStats();
  });
  const metrics = $derived(linkMetrics(app.stats));
  const shownRx = $derived(app.receivers.find((r) => r.selected));
  const shown = $derived(metrics.find((m) => m.key === app.linkMetric) ?? metrics[0]);
</script>

<div class="device">
<section class="card">
  <header>
    <h2>Connection</h2>
    <div class="actions">
      {#if !isDesktop && hasWebSerial}
        <button class="btn" onclick={add} disabled={app.state !== 'idle'}><Icon name="usb" size={16} />Add port…</button>
      {/if}
      <button class="btn" onclick={refresh} disabled={app.state !== 'idle' || probing} aria-label="Refresh ports"><Icon name="refresh" size={16} /></button>
    </div>
  </header>

  {#if !isDesktop && !hasWebSerial}
    <p class="note">This browser has no Web Serial. Use Chrome or Edge, or the desktop app. The demo Tx works anyway.</p>
  {/if}

  <div class="list">
    <PortList {ports} bind:selected disabled={app.state !== 'idle'} {checking} />
  </div>

  <footer>
    <label class="baud">
      <span class="caption">Baud rate</span>
      <select bind:value={app.baud} disabled={app.state !== 'idle'}>
        <option value={0}>Automatic</option>
        {#each [...TX_BAUDS, ...FAST_BAUDS] as b}
          <option value={b}>{b}</option>
        {/each}
      </select>
    </label>
    <span class="status caption">
      {probing
        ? 'Looking for TetherLRS radios on the USB serial adapters…'
        : current?.kind === 'fc' && current.passthrough === undefined && !app.connected
          ? `${current.label} is a flight controller: the Firmware page opens a passthrough to the UART of its radio.`
          : current?.kind === 'tlrs-rx' && !app.connected
          ? `${current.label} is a receiver. Connect opens its settings while it hears no Tx; linked, they come through the ground radio.`
          : app.status}
    </span>
    {#if app.connected}
      <button class="btn" onclick={() => app.disconnect()} disabled={app.state === 'busy'}>Disconnect</button>
    {:else}
      <button class="btn accent" onclick={connect} disabled={!current || (current.kind === 'fc' && current.passthrough === undefined) || app.state !== 'idle' || checking.has(selected)}>
        {app.state === 'connecting' ? 'Connecting…' : 'Connect'}
      </button>
    {/if}
  </footer>
</section>

<section class="radios">
  <div class="card radio">
    <span class="caption">Ground radio (Tx)</span>
    {#if app.connected && app.version && !app.version.onlyRx}
      <span class="name">{app.version.txName}</span>
      <span class="caption">{app.version.txVersion}</span>
    {:else}
      <span class="name muted">Not connected</span>
      <span class="caption">Pick its port and press Connect.</span>
    {/if}
  </div>
  {#if !app.receivers.length}
  <div class="card radio">
    <span class="caption">Receiver (Rx)</span>
    {#if app.version?.rxConnected}
      <span class="name">{app.version.rxName}</span>
      <span class="caption">{app.version.rxVersion}{app.version.onlyRx ? ' · its settings, on its own serial' : ''}</span>
    {:else}
      <span class="name muted">Not connected</span>
      <span class="caption">{app.connected ? 'Power the receiver to read and set its parameters.' : 'Read through the ground radio.'}</span>
    {/if}
  </div>
  {/if}
  <div class="card radio">
    <span class="caption">Link</span>
    {#if app.connected}
      <span class="name">{modeText} · {bandsText}</span>
      <span class="caption">Region {region ?? '–'}{region === 'EU' ? ': European rules apply' : ''}{runs ? ` · ${runs}` : ''}</span>
    {:else}
      <span class="name muted">–</span>
      <span class="caption">Mode, band and region of the link.</span>
    {/if}
  </div>
</section>
</div>

{#if app.receivers.length}
  <ReceiverCards />
{/if}

{#if app.connected && !app.version?.onlyRx && !app.binding}
  <section class="glance">
    {#if shownRx}<h2>Link with {shownRx.title}</h2>{/if}
    <LinkTiles {metrics} selected={shown.key} grid onselect={(k) => (app.linkMetric = k)} />
    <LinkGraph metric={shown} />
  </section>
{/if}

<style>
  .card {
    padding: var(--space-4) var(--space-5) var(--space-5);
  }
  .device > .card {
    display: flex;
    flex-direction: column;
  }
  .device > .card footer {
    margin-top: auto; /* the buttons at the bottom when the card is stretched */
  }
  header {
    display: flex;
    justify-content: space-between;
    align-items: flex-start;
    gap: var(--space-4);
  }
  .actions {
    display: flex;
    gap: var(--space-2);
  }
  .note {
    margin: var(--space-3) 0 0;
    color: var(--warn);
  }
  .list {
    margin: var(--space-4) 0;
  }
  footer {
    display: flex;
    align-items: flex-end;
    gap: var(--space-4);
  }
  @container content (max-width: 440px) {
    footer {
      flex-wrap: wrap;
    }
    footer .status {
      flex: 1 0 100%;
      order: 1;
    }
  }
  .baud {
    display: flex;
    flex-direction: column;
    gap: var(--space-1);
  }
  .status {
    flex: 1;
    padding-bottom: 6px;
  }
  /* the link at a glance fills what is left of the window */
  .glance {
    display: flex;
    flex-direction: column;
    gap: var(--space-3);
    min-height: max(420px, calc(100vh - 470px));
  }
  .glance :global(.graph) {
    flex: 1;
  }
  .device {
    display: grid;
    grid-template-columns: minmax(0, 1fr);
    gap: var(--space-3);
    align-items: stretch; /* the connection as tall as the radios beside it */
  }
  .radios {
    display: grid;
    grid-template-columns: repeat(auto-fit, minmax(220px, 1fr));
    gap: var(--space-3);
  }
  /* wide: the radios in a column beside the connection */
  @container content (min-width: 1000px) {
    .device {
      grid-template-columns: minmax(0, 2fr) minmax(280px, 1fr);
    }
    .radios {
      grid-template-columns: minmax(0, 1fr);
    }
  }
  .radio {
    display: flex;
    flex-direction: column;
    gap: 2px;
    padding: var(--space-4);
  }
  .name {
    font-weight: 600;
    margin-top: var(--space-1);
  }
  .muted {
    color: var(--text-2);
  }
</style>
