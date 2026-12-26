<script lang="ts">
  import { onDestroy, onMount } from 'svelte';
  import { app, statsPage } from '$lib/app.svelte';
  import { linkMetrics } from '$lib/link-metrics';
  import Hint from './Hint.svelte';
  import LinkGraph from './LinkGraph.svelte';
  import LinkTiles from './LinkTiles.svelte';
  import ReceiverTabs from './ReceiverTabs.svelte';

  // live from the moment the page opens; leaving the page gives the serial port back
  onMount(() => {
    void app.startStats();
  });
  onDestroy(() => {
    if (!statsPage(app.page)) void app.stopStats(); // only when leaving for a page without them, not on a rebuild
  });

  const last = $derived(app.stats.findLast((s) => s !== undefined));
  const eu = $derived(app.param('Region')?.text === 'EU');
  const metrics = $derived(linkMetrics(app.stats));
  const current = $derived(metrics.find((m) => m.key === app.linkMetric) ?? metrics[0]);
</script>

<ReceiverTabs />

<LinkTiles {metrics} selected={current.key} onselect={(k) => (app.linkMetric = k)} />

<div class="graph-box"><LinkGraph metric={current} /></div>

{#if eu}
  <section class="card eu">
    <h2>EU rules<Hint text="Frames the Tx held back since it started, because the channel was busy or to stay within the on-time limits. A few now and then are normal; many mean a crowded channel." /></h2>
    <span><span class="caption">Held back for a busy channel</span> {last?.ccaBusy ?? '–'}</span>
    <span><span class="caption">For the on-time limits</span> {last?.limited ?? '–'}</span>
  </section>
{/if}

<style>
  /* what is left of the window */
  .graph-box {
    flex: 1;
    display: flex;
    flex-direction: column;
  }
  .graph-box :global(.graph) {
    flex: 1;
    min-height: 200px;
  }
  .eu {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: var(--space-1) var(--space-5);
    padding: var(--space-2) var(--space-5);
    font-variant-numeric: tabular-nums;
  }
</style>
