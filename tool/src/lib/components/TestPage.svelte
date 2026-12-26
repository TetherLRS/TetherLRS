<script lang="ts">
  import { onDestroy, onMount } from 'svelte';
  import { app, statsPage } from '$lib/app.svelte';
  import BenchmarkCard from './BenchmarkCard.svelte';
  import ReceiverTabs from './ReceiverTabs.svelte';
  import ScanCard from './ScanCard.svelte';

  // the stats tell when the receiver comes and goes
  onMount(() => {
    void app.startStats();
  });
  onDestroy(() => {
    void app.stopScan();
    if (!statsPage(app.page)) void app.stopStats(); // only when leaving for a page without them, not on a rebuild
  });
</script>

<div class="tests">
  <ReceiverTabs />
  <BenchmarkCard />
  <ScanCard />
</div>

<style>
  .tests {
    display: flex;
    flex-direction: column;
    gap: var(--space-3);
    padding-bottom: var(--space-5);
  }
</style>
