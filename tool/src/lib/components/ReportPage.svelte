<script lang="ts">
  import { onMount } from 'svelte';
  import { app } from '$lib/app.svelte';
  import { reportName } from '$lib/report';
  import { saveFile } from '$lib/save';
  import Icon from './Icon.svelte';

  const ISSUES = 'https://github.com/TetherLRS/TetherLRS/issues/new?template=bug-report.yml';

  let text = $state('');
  let making = $state(false);
  let copied = $state(false);
  let made = new Date();

  async function make() {
    if (making) return;
    making = true;
    copied = false;
    try {
      made = new Date();
      text = await app.report();
    } finally {
      making = false;
    }
  }
  onMount(make);

  async function copy() {
    await navigator.clipboard.writeText(text);
    copied = true;
  }
</script>

<section class="card">
  <p>
    One file with what the radios and this tool say: boards, versions, settings, the event logs of both radios, the link's last minute.
    The bind phrase and the link key are left out. Nothing is sent: save the file, look at it below, and attach it to your issue.
  </p>
  <div class="actions">
    <button class="btn accent" onclick={() => saveFile(text, reportName(made), 'text/plain')} disabled={making || !text}><Icon name="save" size={16} />Save file</button>
    <button class="btn" onclick={copy} disabled={making || !text}><Icon name={copied ? 'check' : 'copy'} size={16} />{copied ? 'Copied' : 'Copy'}</button>
    <button class="btn" onclick={make} disabled={making || app.state === 'connecting' || app.state === 'busy'}><Icon name="refresh" size={16} />Make it again</button>
    <a class="btn" href={ISSUES} target="_blank" rel="noreferrer">Open an issue on GitHub</a>
  </div>
  {#if !app.connected}
    <p class="caption">No radio is connected: connect it on the Device page first if it still answers, so its own log is in the file.</p>
  {:else if !app.version?.rxConnected}
    <p class="caption">The receiver is not connected, so its log is not in the file. Alone on a USB adapter, with its Tx off, it can be connected on the Device page.</p>
  {/if}
  <pre class="out mono" aria-label="The report">{making ? 'Asking the radios…' : text}</pre>
</section>

<style>
  .card {
    display: flex;
    flex-direction: column;
    gap: var(--space-3);
    padding: var(--space-4) var(--space-5) var(--space-5);
  }
  p {
    margin: 0;
    max-width: 85ch;
  }
  .actions {
    display: flex;
    flex-wrap: wrap;
    gap: var(--space-2);
  }
  a.btn {
    color: inherit;
    text-decoration: none;
  }
  .out {
    margin: 0;
    height: max(260px, calc(100vh - 290px));
    overflow: auto;
    padding: var(--space-3);
    border-radius: var(--r-control);
    border: 1px solid var(--stroke);
    background: var(--bg);
    white-space: pre;
    user-select: text;
  }
</style>
