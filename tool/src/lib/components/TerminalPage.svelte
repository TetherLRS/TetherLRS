<script lang="ts">
  import { tick } from 'svelte';
  import { app } from '$lib/app.svelte';
  import { reportName } from '$lib/report';
  import { saveFile } from '$lib/save';
  import Hint from './Hint.svelte';
  import Icon from './Icon.svelte';

  const ISSUES = 'https://github.com/TetherLRS/TetherLRS/issues/new?template=bug-report.yml';

  let input = $state('');
  let history: string[] = [];
  let back = 0; // how far up the history the arrows went
  let out: HTMLPreElement | undefined = $state();

  $effect(() => {
    void app.terminal.length;
    tick().then(() => out?.scrollTo({ top: out.scrollHeight }));
  });

  // what a bug report needs, as one file: nothing is sent
  let making = $state(false);
  let saved = $state('');
  async function saveLog() {
    making = true;
    saved = '';
    try {
      const name = reportName(new Date());
      saveFile(await app.report(), name, 'text/plain');
      saved = name;
    } finally {
      making = false;
    }
  }

  async function send() {
    const cmd = input.trim();
    if (!cmd) return;
    history = [...history.filter((h) => h !== cmd), cmd].slice(-50);
    back = 0;
    input = '';
    await app.runCommand(cmd);
  }

  function key(e: KeyboardEvent) {
    if (e.key === 'Enter') {
      e.preventDefault();
      void send();
    } else if (e.key === 'ArrowUp' && back < history.length) {
      e.preventDefault();
      back++;
      input = history[history.length - back];
    } else if (e.key === 'ArrowDown' && back > 0) {
      e.preventDefault();
      back--;
      input = back ? history[history.length - back] : '';
    }
  }
</script>

<section class="card">
  <div class="head">
    <h2>Tx command line</h2>
    <p class="caption">The Tx's own CLI: <span class="mono">pl</span>, <span class="mono">p tx_power = 2</span>, <span class="mono">v</span>, <span class="mono">listfreqs</span>, SiK's <span class="mono">ATI5</span>… Changes count as unsaved until Save.</p>
  </div>
  <pre class="out mono" bind:this={out} aria-live="polite">{app.terminal.join('\n') || (app.connected ? 'Type a command below, h for the list.' : 'Connect a radio on the Device page first.')}</pre>
  <div class="line">
    <input type="text" class="mono" bind:value={input} onkeydown={key} placeholder="command" spellcheck="false" autocomplete="off" disabled={app.state !== 'connected' || app.streaming} aria-label="Command" />
    <button class="btn accent" onclick={send} disabled={!input.trim() || app.state !== 'connected' || app.streaming}>Send</button>
    <button class="btn" onclick={() => (app.terminal = [])} disabled={!app.terminal.length}>Clear</button>
  </div>
</section>

<section class="card report">
  <div class="text">
    <h2>Something wrong?<Hint text="One text file with the boards, versions and settings, the event logs of both radios, the link's last minute and what was done in this tool. The bind phrase and the link key are left out. Make it before switching the radios off: their logs do not outlive the power." /></h2>
    <p class="caption">
      {#if making}
        Asking the radios…
      {:else if saved}
        {saved} is in your downloads: read it, then attach it to <a href={ISSUES} target="_blank" rel="noreferrer">a new issue</a>.
      {:else if !app.connected}
        No radio is connected: if it still answers, connect it first, so its own log is in the file.
      {:else if !app.version?.rxConnected}
        The receiver is not connected, so its log will not be in the file.
      {:else}
        Nothing is sent: the file is yours to read and attach.
      {/if}
    </p>
  </div>
  <button class="btn" onclick={saveLog} disabled={making || app.state === 'connecting' || app.state === 'busy'}><Icon name="save" size={16} />Save log for a GitHub issue</button>
</section>

<style>
  .card.report {
    flex-flow: row wrap;
    align-items: center;
    justify-content: space-between;
    margin-bottom: var(--space-4);
  }
  .report .text {
    flex: 1 1 320px;
  }
  .report a {
    color: var(--accent);
  }
  .report p {
    margin: var(--space-1) 0 0;
  }
  .card {
    display: flex;
    flex-direction: column;
    gap: var(--space-3);
    padding: var(--space-4) var(--space-5) var(--space-5);
  }
  .head p {
    margin: var(--space-1) 0 0;
  }
  .head .mono {
    font-size: 12px;
  }
  .out {
    margin: 0;
    height: max(260px, calc(100vh - 400px)); /* as tall as the window allows */
    overflow: auto;
    padding: var(--space-3);
    border-radius: var(--r-control);
    border: 1px solid var(--stroke);
    background: var(--bg);
    white-space: pre-wrap;
  }
  .line {
    display: flex;
    gap: var(--space-2);
  }
  input {
    flex: 1;
    min-width: 0;
  }
</style>
