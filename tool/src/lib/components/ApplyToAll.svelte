<script lang="ts">
  import { app } from '$lib/app.svelte';
  import type { Param } from '$lib/device/cli-parse';
  import { COPIED } from '$lib/device/rx-copy';
  import { paramMeta } from '$lib/param-meta';
  import type { Receiver } from '$lib/receivers';
  import Icon from './Icon.svelte';

  // the last row of the receiver's card: its settings for the others too, and what became of it
  let { from, params }: { from: Receiver; params: Param[] } = $props();

  const and = (l: string[]) => (l.length < 2 ? (l[0] ?? '') : `${l.slice(0, -1).join(', ')} and ${l.at(-1)}`);
  const title = (slot: number) => app.receivers[slot]?.title ?? `Receiver ${slot}`;
  const others = $derived(app.receivers.filter((r) => r.connected && r.slot !== from.slot));
  const off = $derived(app.receivers.filter((r) => !r.connected));
  const own = $derived(params.filter((p) => !COPIED.includes(p.name)).map((p) => paramMeta(p.name).label));
  const same = $derived(app.rxCopy.done?.filter((r) => !r.silent && !r.kept.length).map((r) => title(r.slot)) ?? []);
  const not = $derived(app.rxCopy.done?.filter((r) => r.silent || r.kept.length) ?? []);
</script>

<div class="row">
  <div class="text" role="status">
    {#if app.rxCopy.slot !== undefined}
      <span>{app.rxCopy.checking ? 'Checking' : 'Setting'} {title(app.rxCopy.slot)}…</span>
    {:else if app.rxCopy.done}
      {#if same.length}
        <span class="result ok"><Icon name="check" size={16} />{and(same)} {same.length > 1 ? 'have' : 'has'} these settings now. Save to keep them.</span>
      {/if}
      {#each not as r (r.slot)}
        <span class="result warn"><Icon name="warning" size={16} />{r.silent ? `${title(r.slot)} did not answer.` : `${title(r.slot)} cannot take ${and(r.kept.map((n) => paramMeta(n).label))}: it keeps its own.`}</span>
      {/each}
    {:else}
      <span>The same for the other receivers</span>
      <span class="caption">
        {#if others.length}Goes to {and(others.map((r) => r.title))}{own.length ? `, without ${and(own)}` : ''}.{/if}
        {#if off.length}{and(off.map((r) => r.title))} {off.length > 1 ? 'are' : 'is'} not connected.{/if}
      </span>
    {/if}
  </div>
  <button class="btn" onclick={() => app.applyToReceivers()} disabled={!others.length || app.state !== 'connected' || app.streaming}>Apply to all receivers</button>
</div>

<style>
  .row {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: var(--space-5);
    min-height: 64px;
    padding: var(--space-3) var(--space-4);
    border-top: 1px solid var(--stroke);
  }
  .text {
    display: flex;
    flex-direction: column;
    gap: 2px;
    min-width: 0;
  }
  .btn {
    flex: none;
  }
  .result {
    display: flex;
    align-items: flex-start;
    gap: var(--space-2);
  }
  .result :global(svg) {
    flex: none;
    margin-top: 2px;
  }
  .ok :global(svg) {
    color: var(--ok);
  }
  .warn :global(svg) {
    color: var(--warn);
  }
</style>
