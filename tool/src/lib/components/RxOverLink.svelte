<script lang="ts">
  import { app } from '$lib/app.svelte';
  import { chooseEnv, keepsSettings } from '$lib/firmware/manifest';
  import InfoBar from './InfoBar.svelte';
  import ReceiverTabs from './ReceiverTabs.svelte';

  // a new firmware for the receiver the ground radio is linked with, through the link
  const up = $derived(app.rxUpdate);
  const name = $derived(app.version?.rxName ?? 'Receiver');
  const own = $derived(app.receivers.find((r) => r.selected)?.title); // with several receivers: boards of one kind have the same name
  const runs = $derived(app.version?.rxVersion);
  const env = $derived(app.manifest && chooseEnv(app.manifest, 'Rx', 'TetherLRS', app.version?.rxName));
  const info = $derived(env ? app.manifest?.[env] : undefined);

  const why = $derived(
    !app.manifest
      ? app.manifestError || 'Loading the firmware list…'
      : !info
        ? `The firmware list has no build for ${name}.`
        : !info.chip.startsWith('esp32')
          ? 'This board has no room for a second firmware: update it by cable, or through its autopilot.'
          : !keepsSettings(runs, info.version)
            ? `The firmware list has ${info.version}: the ground radio would not hear another major version. Update both by cable.`
            : '',
  );

  const pct = $derived(up.total ? Math.floor((up.sent / up.total) * 100) : 0);
  const doing = $derived(
    {
      asking: 'Asking the receiver',
      preparing: 'The receiver makes room for it, the link stops for some seconds',
      sending: `Sending, ${pct} %${up.leftS ? `, about ${up.leftS < 90 ? `${up.leftS} s` : `${Math.round(up.leftS / 60)} min`} left` : ''}`,
      checking: 'The receiver checks it',
      restarting: 'The receiver restarts with it and looks for the ground radio',
    }[up.step],
  );
</script>

<ReceiverTabs />

<div class="head">
  <h2>{own ?? name}</h2>
  <span class="caption">
    {own ? name : 'TetherLRS receiver'}{runs ? ` · ${runs}` : ''} · over the link of {app.version?.txName.replace(/ TX$/i, '')}
  </span>
</div>

<InfoBar kind="warning" text="Not while you need the link: it stops for some seconds first, and the receiver restarts at the end." />

<div class="line">
  {#if info}
    <span class="new">
      <span class="version">{info.version}{runs === info.version ? ', which it runs already' : ''}</span>
      <span class="caption">{info.env} · {Math.round(info['firmware.bin'].size / 1024)} KB</span>
    </span>
  {/if}
  {#if up.running}
    <button class="btn" onclick={() => app.stopRxUpdate()} disabled={up.stopping || up.step === 'restarting'}>Stop</button>
  {:else}
    <button class="btn" class:accent={runs !== info?.version} onclick={() => info && app.startRxUpdate(info)} disabled={!!why || app.state !== 'connected'}>
      {runs === info?.version ? 'Write it again' : 'Update'}
    </button>
  {/if}
</div>

{#if why}<p class="caption">{why}</p>{/if}

{#if up.running}
  <div class="progress" role="status">
    <progress max="1" value={up.step === 'sending' ? pct / 100 : up.step === 'checking' || up.step === 'restarting' ? 1 : undefined}></progress>
    <span class="caption">{doing}</span>
  </div>
{:else if up.error}
  <InfoBar kind={up.error.startsWith('stopped') ? 'info' : 'error'} text="Not updated: {up.error}." />
{:else if up.done}
  <InfoBar kind="success" text={up.done} />
{/if}

<p class="caption">
  Its settings and the bind phrase stay. The new firmware counts only once it has found the ground radio: if it does not within a minute, the receiver goes back by itself to the one it runs now.
</p>

<style>
  .head,
  .new,
  .progress {
    display: flex;
    flex-direction: column;
    gap: 2px;
  }
  .progress {
    gap: var(--space-2);
  }
  .line {
    display: flex;
    align-items: center;
    gap: var(--space-4);
    flex-wrap: wrap;
  }
  .version {
    font-weight: 600;
  }
  p {
    margin: 0;
  }
  progress {
    width: 100%;
    height: 4px;
    accent-color: var(--accent);
  }
</style>
