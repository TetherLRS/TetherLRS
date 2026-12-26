<script lang="ts">
  import { app } from '$lib/app.svelte';
  import { SECTIONS, paramHidden, paramSection } from '$lib/param-meta';
  import ParamRow from './ParamRow.svelte';
  import AdvancedTools from './AdvancedTools.svelte';
  import InfoBar from './InfoBar.svelte';
  import Icon from './Icon.svelte';
  import Hint from './Hint.svelte';
  import ReceiverTabs from './ReceiverTabs.svelte';
  import ApplyToAll from './ApplyToAll.svelte';

  const visible = $derived(app.params.filter((p) => !paramHidden(p)));
  const bySection = $derived(Object.fromEntries(SECTIONS.map((s) => [s.id, visible.filter((p) => paramSection(p.name) === s.id)])));

  const shownRx = $derived(app.receivers.find((r) => r.selected));

  // options in the background, so the lists are complete when opened
  $effect(() => {
    const names = visible.filter((p) => p.kind === 'list').map((p) => p.name);
    void (async () => {
      for (const n of names) {
        if (!app.connected || app.streaming) return;
        if (!app.options[n]) await app.loadOptions(n);
      }
    })();
  });
</script>

{#if app.version?.onlyRx}
  <InfoBar kind="info" text="The receiver alone, while it hears no Tx. Saving writes these and restarts it; the radio link settings must be the same as on its Tx." />
{/if}
{#if app.unsaved}
  <InfoBar kind="warning" text="Changes are active but not stored. Saving restarts the radios if a link setting changed." />
{/if}

<ReceiverTabs />

<div class="sections">
  {#each SECTIONS as s}
    {#if bySection[s.id]?.length}
      <section class="card section">
        {#if s.id === 'advanced'}
          <h2>
            <button class="head fold" aria-expanded={app.advancedOpen} onclick={() => (app.advancedOpen = !app.advancedOpen)}>
              <span class="fold-text">{s.title}<span class="caption">{s.help}</span></span>
              <span class="chevron" class:open={app.advancedOpen}><Icon name="chevron" size={16} /></span>
            </button>
          </h2>
        {:else}
          <div class="head">
            <h2>{s.id === 'air' && shownRx ? `${shownRx.title} (Rx)` : s.title}{#if 'help' in s}<Hint text={s.help} />{/if}</h2>
          </div>
        {/if}
        {#if s.id !== 'advanced' || app.advancedOpen}
          <fieldset disabled={!!app.newerRadio}>
            {#each bySection[s.id] as p (p.name)}
              <ParamRow param={p} />
            {/each}
            {#if s.id === 'advanced'}<AdvancedTools />{/if}
            {#if s.id === 'air' && shownRx?.connected}<ApplyToAll from={shownRx} params={bySection.air} />{/if}
          </fieldset>
        {/if}
      </section>
    {/if}
  {/each}
</div>

{#if app.version && !app.version.rxConnected}
  <p class="caption">Receiver parameters appear when the receiver is connected.</p>
{/if}

<div class="savebar">
  <button class="btn" onclick={() => app.refresh()} disabled={app.state !== 'connected'}><Icon name="refresh" size={16} />Reload</button>
  <button class="btn accent" onclick={() => app.save()} disabled={!app.unsaved || app.state !== 'connected'}>Save to radios</button>
</div>

<style>
  /* side by side as the width allows, one to three columns; columns, not a grid, so a short section and the next
     one stack without a hole under the short one */
  .sections {
    columns: 460px;
    column-gap: var(--space-3);
  }
  .section {
    break-inside: avoid;
    margin-bottom: var(--space-3);
    padding: var(--space-1) 0;
  }
  fieldset {
    display: contents;
  }
  .head {
    padding: var(--space-3) var(--space-4) var(--space-2);
  }
  .fold {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: var(--space-3);
    width: 100%;
    border: none;
    border-radius: var(--r-card);
    background: none;
    color: inherit;
    font: inherit;
    text-align: left;
    padding-bottom: var(--space-3);
  }
  .fold:hover {
    background: var(--hover);
  }
  .fold-text {
    display: flex;
    flex-direction: column;
    gap: 2px;
  }
  .fold-text .caption {
    font-weight: 400;
  }
  .chevron {
    display: inline-flex;
    color: var(--text-2);
    transition: transform 0.15s;
  }
  .chevron.open {
    transform: rotate(180deg);
  }
  .savebar {
    position: sticky;
    bottom: 0;
    display: flex;
    justify-content: flex-end;
    gap: var(--space-2);
    padding: var(--space-3) 0;
    background: linear-gradient(to bottom, transparent, var(--bg) 30%);
  }
</style>
