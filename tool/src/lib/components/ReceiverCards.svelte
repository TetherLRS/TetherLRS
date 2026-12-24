<script lang="ts">
  import { app } from '$lib/app.svelte';
  import { polylines } from '$lib/link-metrics';
  import type { Receiver } from '$lib/receivers';
  import Hint from './Hint.svelte';
  import Icon from './Icon.svelte';

  // the receivers of one ground radio, a card each: which is which, how each one's link is, and the one the pages show
  let naming = $state<number | undefined>();
  let name = $state('');

  const disabled = $derived(app.state !== 'connected' || app.binding);
  const up = $derived(app.receivers.filter((r) => r.connected).length);
  const line = (slot: number) => polylines(app.stats.map((s) => s?.mp?.find((m) => m.slot === slot)?.lq), 0, 100, 240, 32);

  function rename(r: Receiver) {
    naming = r.slot;
    name = app.rxNames[r.slot] ?? '';
  }
  function named() {
    if (naming !== undefined) app.nameRx(naming, name);
    naming = undefined;
  }
  function key(e: KeyboardEvent) {
    if (e.key === 'Enter') named();
    if (e.key === 'Escape') naming = undefined;
  }
  const focus = (el: HTMLInputElement) => el.select();
</script>

<section class="receivers">
  <header>
    <h2>Receivers<Hint text="This ground radio serves more than one. What it is fed goes to all of them, what each sends comes out of its serial port. The parameters, the graphs and the tests are of the one picked here. The number is the receiver's reply slot, which it keeps; the pencil gives it a name, on this computer." /></h2>
    <span class="caption">{up} of {app.receivers.length} connected</span>
  </header>
  <div class="cards" class:four={app.receivers.length === 4}>
    {#each app.receivers as r (r.slot)}
      <article class="card" class:selected={r.selected}>
        {#if !r.selected}
          <button class="pick" onclick={() => app.selectRx(r.slot)} {disabled} aria-label="Show {r.title}" title="Show this receiver"></button>
        {/if}
        <div class="top">
          <span class="dot" class:on={r.connected}></span>
          {#if naming === r.slot}
            <input type="text" maxlength="20" placeholder="Receiver {r.slot}" bind:value={name} onblur={named} onkeydown={key} use:focus aria-label="Name of receiver {r.slot}" />
          {:else}
            <span class="name">{r.title}</span>
            <button class="icon" onclick={() => rename(r)} aria-label="Name {r.title}" title="Give it a name"><Icon name="edit" size={16} /></button>
          {/if}
          {#if app.selecting === r.slot}<span class="caption state">Asking it…</span>{:else if r.selected}<span class="caption state">Shown</span>{/if}
        </div>
        <span class="caption board">
          {#if r.connected}{[app.rxNames[r.slot] ? `Receiver ${r.slot}` : '', r.board ?? 'Reading its board…', r.version].filter(Boolean).join(' · ')}{:else}Not connected{/if}
        </span>
        <div class="link">
          {#if r.connected}
            <svg viewBox="0 0 240 32" preserveAspectRatio="none" aria-hidden="true">
              {#each line(r.slot) as points}<polyline {points} />{/each}
            </svg>
            <span class="figure">{r.lq ?? '–'} %</span>
            <span class="figure">{r.rssi !== undefined ? `${r.rssi} dBm`.replace('-', '−') : '–'}</span>
          {:else}
            <button class="btn" onclick={() => app.bind(r.slot)} {disabled}>Bind a receiver here</button>
          {/if}
        </div>
      </article>
    {/each}
  </div>
</section>

<style>
  .receivers {
    display: flex;
    flex-direction: column;
    gap: var(--space-2);
  }
  header {
    display: flex;
    align-items: center;
    gap: var(--space-3);
    margin-top: var(--space-2);
  }
  .cards {
    display: grid;
    grid-template-columns: repeat(auto-fit, minmax(260px, 1fr));
    gap: var(--space-3);
  }
  /* never three and one */
  @container content (min-width: 560px) and (max-width: 1130px) {
    .cards.four {
      grid-template-columns: repeat(2, minmax(0, 1fr));
    }
  }
  .card {
    position: relative;
    display: flex;
    flex-direction: column;
    gap: 2px;
    padding: var(--space-3) var(--space-4);
  }
  .card.selected {
    border-color: var(--accent);
    background: var(--selected);
  }
  /* the whole card picks the receiver; its own buttons lie above */
  .pick {
    position: absolute;
    inset: 0;
    border: none;
    border-radius: var(--r-card);
    background: none;
  }
  .pick:hover:not(:disabled) {
    background: var(--hover);
  }
  .top {
    display: flex;
    align-items: center;
    gap: var(--space-2);
    min-height: 32px;
  }
  .dot {
    flex: none;
    width: 8px;
    height: 8px;
    border-radius: 50%;
    background: var(--text-3);
  }
  .dot.on {
    background: var(--ok);
  }
  .name {
    font-weight: 600;
    min-width: 0;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }
  input {
    position: relative;
    flex: 1;
    min-width: 0;
  }
  .icon {
    position: relative;
    display: inline-flex;
    flex: none;
    padding: var(--space-1);
    border: none;
    border-radius: var(--r-control);
    background: none;
    color: var(--text-2);
  }
  .icon:hover {
    background: var(--hover);
    color: var(--text);
  }
  .state {
    margin-left: auto;
    white-space: nowrap;
  }
  .board {
    padding-left: var(--space-4);
  }
  .link {
    display: flex;
    align-items: center;
    gap: var(--space-4);
    min-height: 36px;
    margin-top: var(--space-1);
    padding-left: var(--space-4);
  }
  .link .btn {
    position: relative;
  }
  .figure {
    font-variant-numeric: tabular-nums;
    white-space: nowrap;
  }
  svg {
    flex: 1;
    min-width: 0;
    height: 28px;
  }
  polyline {
    fill: none;
    stroke: var(--accent);
    stroke-width: 1.5;
    stroke-linecap: round;
    vector-effect: non-scaling-stroke;
  }
</style>
