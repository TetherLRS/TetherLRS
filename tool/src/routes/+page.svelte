<script lang="ts">
  import { onMount } from 'svelte';
  import { version } from '../../package.json';
  import { app } from '$lib/app.svelte';
  import NavPane from '$lib/components/NavPane.svelte';
  import InfoBar from '$lib/components/InfoBar.svelte';
  import DevicePage from '$lib/components/DevicePage.svelte';
  import ParamsPage from '$lib/components/ParamsPage.svelte';
  import LinkPage from '$lib/components/LinkPage.svelte';
  import TestPage from '$lib/components/TestPage.svelte';
  import FirmwarePage from '$lib/components/FirmwarePage.svelte';
  import HistoryPage from '$lib/components/HistoryPage.svelte';
  import TerminalPage from '$lib/components/TerminalPage.svelte';
  import { note } from '$lib/journal';
  import { isDesktop } from '$lib/serial/ports';

  const titles = { device: 'Device', params: 'Parameters', link: 'Link', test: 'Test', history: 'History', terminal: 'Terminal', firmware: 'Firmware' };
  const RELEASES = 'https://github.com/TetherLRS/TetherLRS/releases';

  // the web app is always the one of the site
  onMount(() => {
    if (isDesktop) void app.checkForUpdate();
  });
</script>

<svelte:window
  onerror={(e: Event | string) => note(`fault: ${e instanceof ErrorEvent ? e.message : e}`)}
  onunhandledrejection={(e: PromiseRejectionEvent) => note(`fault: ${e.reason instanceof Error ? e.reason.message : e.reason}`)}
/>

<div class="shell">
  <NavPane />
  <main>
    <div class="content" class:fill={app.page === 'link' || app.page === 'test'}>
      <h1>{titles[app.page]}</h1>
      {#if app.error}
        <InfoBar kind="error" text={app.error} onclose={() => (app.error = '')} />
      {/if}
      {#if app.newRelease}
        <InfoBar kind="info" text="TetherLRS {app.newRelease} is out, this app is {version}." link={{ text: 'Download it', href: `${RELEASES}/tag/${app.newRelease}` }} onclose={() => (app.newRelease = '')} />
      {/if}
      {#if app.newerRadio}
        <InfoBar kind="warning" text="This radio runs {app.newerRadio}, newer than this app ({version}): the Parameters page shows its settings, but does not change them." link={{ text: 'All versions', href: RELEASES }} />
      {/if}
      {#if app.page === 'device'}
        <DevicePage />
      {:else if app.page === 'params'}
        <ParamsPage />
      {:else if app.page === 'link'}
        <LinkPage />
      {:else if app.page === 'test'}
        <TestPage />
      {:else if app.page === 'history'}
        <HistoryPage />
      {:else if app.page === 'terminal'}
        <TerminalPage />
      {:else}
        <FirmwarePage />
      {/if}
    </div>
  </main>
</div>

<style>
  .shell {
    display: flex;
    height: 100vh;
  }
  main {
    flex: 1;
    min-width: 0;
    overflow-y: auto;
    background: var(--bg);
    border-top-left-radius: var(--r-card);
    border-left: 1px solid var(--stroke);
    border-top: 1px solid var(--stroke);
    margin-top: var(--space-1);
  }
  .content {
    display: flex;
    flex-direction: column;
    gap: var(--space-3);
    padding: var(--space-5) var(--space-6) 0;
    container: content / inline-size; /* the pages lay out by the width they get, not the window's */
  }
  /* a page at least as tall as the window */
  .fill {
    min-height: 100%;
    padding-bottom: var(--space-5);
  }
  h1 {
    margin-bottom: var(--space-2);
  }
</style>
