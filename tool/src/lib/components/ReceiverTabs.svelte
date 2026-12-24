<script lang="ts">
  import { app, statsPage } from '$lib/app.svelte';

  // with several receivers: which one the page is of, and the others a click away
  const disabled = $derived(app.state !== 'connected' || app.binding || app.bench.running || app.rxUpdate.running);
</script>

{#if app.receivers.length}
  <div class="tabs" role="tablist" aria-label="Receiver">
    {#each app.receivers as r (r.slot)}
      {@const on = app.selecting === undefined ? r.selected : app.selecting === r.slot}
      <button role="tab" class:on aria-selected={on} onclick={() => !on && app.selectRx(r.slot)} {disabled} title={r.board ?? 'Not connected'}>
        <span class="dot" class:up={r.connected}></span>
        <span class="title">{r.title}</span>
        {#if r.connected && r.lq !== undefined && statsPage(app.page)}<!-- elsewhere the number would stand still --><span class="caption">{r.lq} %</span>{/if}
      </button>
    {/each}
  </div>
{/if}

<style>
  .tabs {
    display: flex;
    flex-wrap: wrap;
    gap: var(--space-1);
  }
  button {
    position: relative;
    display: inline-flex;
    align-items: center;
    gap: var(--space-2);
    min-height: 36px;
    padding: 0 var(--space-3);
    border: none;
    border-radius: var(--r-control);
    background: none;
  }
  button:hover:not(:disabled) {
    background: var(--hover);
  }
  .on .title {
    font-weight: 600;
  }
  .on::after {
    content: '';
    position: absolute;
    left: var(--space-3);
    right: var(--space-3);
    bottom: 0;
    height: 3px;
    border-radius: 2px;
    background: var(--accent);
  }
  .title {
    max-width: 180px;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }
  .caption {
    font-variant-numeric: tabular-nums;
  }
  .dot {
    width: 8px;
    height: 8px;
    border-radius: 50%;
    background: var(--text-3);
  }
  .dot.up {
    background: var(--ok);
  }
</style>
