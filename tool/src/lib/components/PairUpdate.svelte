<script lang="ts">
  import { onMount } from 'svelte';
  import { app } from '$lib/app.svelte';
  import { pair, type PairRow } from '$lib/firmware/pair.svelte';
  import { radios } from '$lib/firmware/radios.svelte';
  import Icon from './Icon.svelte';
  import InfoBar from './InfoBar.svelte';

  onMount(() => pair.clear());

  const rows = $derived(pair.rows);
  const version = $derived(rows.at(-1)?.info?.version);
  const already = $derived(rows.every((r) => r.runs === r.info?.version));
  const all = $derived(rows.length === 2 ? 'both' : `all ${rows.length}`);
  const why = $derived(
    !app.manifest ? app.manifestError || 'Loading the firmware list…' : rows.length < 2 ? 'No receiver is connected.' : rows.some((r) => r.why) ? 'One of them cannot take part: the others go one at a time, from the list.' : '',
  );
  const part = (r: PairRow) => (r.state === 'writing' ? radios.progress : r.state === 'sending' ? (r.part ?? 0) : undefined);
  const left = (s?: number) => (s === undefined ? '' : `, about ${s < 90 ? `${s} s` : `${Math.round(s / 60)} min`} left`);
  const pct = (r: PairRow) => `${Math.floor((part(r) ?? 0) * 100)} %`;
  const doing = (r: PairRow) =>
    ({
      waits: r.slot === undefined ? 'Its turn comes when the receivers have it' : 'Waits for its turn',
      sending: r.part ? `Gets it over the link, ${pct(r)}${left(r.leftS)}` : 'Makes room for it, the link stops for some seconds',
      'has it': 'Has it, checked. Goes on with the one before until all of them have it',
      starts: 'Restarts with it and looks for the ground radio',
      writing: `Written by cable, ${pct(r)}`,
      done: 'Runs it',
      failed: 'Not updated',
    })[r.state ?? 'waits'];
</script>

<div class="head">
  <h2>{rows.length > 2 ? 'Ground radio and receivers' : 'Ground radio and receiver'}</h2>
  <span class="caption">{version ? `${all[0].toUpperCase()}${all.slice(1)} to ${version}, in one go` : 'In one go'}</span>
</div>

{#if !pair.done}<InfoBar kind="warning" text="Not while you need the link: it stops, and all of them restart. Leave them powered until the end." />{/if}

<ol>
  {#each rows as r (r.slot ?? 'ground')}
    <li>
      <div class="line">
        <span class="what"><span class="title">{r.title}</span><span class="caption">{r.board}{r.slot === undefined ? ', by cable' : ', over the link'}</span></span>
        <span class="versions">
          {#if r.state === 'done'}
            <Icon name="check" size={16} />{r.runs}
          {:else}
            <span class="caption">{r.runs ?? 'unknown'}</span>{#if r.info && !r.why}<span class="caption">→</span>{r.info.version}{/if}
          {/if}
        </span>
      </div>
      {#if r.why}
        <span class="caption">{r.why}</span>
      {:else if r.state && r.state !== 'done'}
        {#if r.state === 'sending' || r.state === 'writing' || r.state === 'starts'}<progress max="1" value={r.state === 'starts' || !part(r) ? undefined : part(r)}></progress>{/if}
        <span class="caption" role={r.state === 'waits' || r.state === 'has it' ? undefined : 'status'}>{doing(r)}</span>
      {/if}
    </li>
  {/each}
</ol>

{#if pair.away.length && !pair.running}
  <InfoBar kind="warning" text="{pair.away.join(' and ')} {pair.away.length > 1 ? 'are' : 'is'} not connected and would keep the old firmware: connect {pair.away.length > 1 ? 'them' : 'it'} first." />
{/if}

{#if pair.error}<InfoBar kind={pair.error.startsWith('Stopped') ? 'info' : 'error'} text={pair.error} />{/if}
{#if pair.done}<InfoBar kind="success" text={pair.done} />{/if}

<div class="actions">
  {#if pair.running}
    <button class="btn" onclick={() => pair.stop()} disabled={pair.stopping || !pair.canStop}>Stop</button>
    {#if !pair.canStop}<span class="caption">From here on it goes to the end</span>{/if}
  {:else}
    <button class="btn" class:accent={!already} onclick={() => pair.start()} disabled={!!why || app.state !== 'connected'}>{already ? `Write ${all} again` : `Update ${all}`}</button>
    {#if why}<span class="caption">{why}</span>{/if}
  {/if}
</div>

<p class="caption">
  Settings and bind phrase stay. The receiver gets the new firmware first and keeps running the one it has. Then it restarts, and the ground radio gets its own by cable. If something goes wrong on the way they still find each other: a receiver that hears no ground radio tries the new firmware and the one before in turn, a minute each.
</p>

<style>
  .head,
  .what {
    display: flex;
    flex-direction: column;
    gap: 2px;
  }
  ol {
    list-style: none;
    margin: 0;
    padding: 0;
  }
  li {
    display: flex;
    flex-direction: column;
    gap: var(--space-2);
    padding: var(--space-3) 0;
    border-top: 1px solid var(--stroke);
  }
  li:last-child {
    border-bottom: 1px solid var(--stroke);
  }
  .line,
  .actions,
  .versions {
    display: flex;
    align-items: center;
    gap: var(--space-3);
    flex-wrap: wrap;
  }
  .line {
    justify-content: space-between;
  }
  .versions {
    gap: var(--space-2);
    font-weight: 600;
    font-variant-numeric: tabular-nums;
  }
  .versions .caption {
    font-weight: 400;
  }
  .versions :global(svg) {
    color: var(--ok);
  }
  .title {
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
