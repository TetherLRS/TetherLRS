import { describe, expect, it } from 'vitest';
import { DemoSerialPort } from '../serial/demo-port';
import { DeviceLink } from './link';
import { TxSession } from './tx';
import { optionArg, type LinkStats } from './cli-parse';

async function session() {
  const port = new DemoSerialPort();
  const link = new DeviceLink(port as unknown as SerialPort);
  await link.open(57600);
  return { port, link, tx: new TxSession(link) };
}

describe('a session with the demo Tx', () => {
  it('enters the CLI with +++, also when already there', async () => {
    const { link, tx } = await session();
    expect(await tx.enterCommandMode()).toBe(true);
    expect(await tx.enterCommandMode()).toBe(true);
    expect(await tx.enterCommandMode(false)).toBe(false); // it should have restarted, and has not
    await link.close();
  }, 10000);

  it('reads version and parameters, sets and rejects values', async () => {
    const { link, tx } = await session();
    await tx.enterCommandMode();
    expect((await tx.version())?.txName).toBe('DAKEFPV 900 MAX 1W TX');
    const params = await tx.params();
    expect(params.find((p) => p.name === 'Mode')?.text).toBe('Auto');
    expect(params.find((p) => p.name === 'RF Ortho')?.unavailable).toBe(true);
    expect((await tx.options('Mode')).list?.map((o) => o.text)).toEqual(['Fast+', 'Fast', 'Medium', 'Long', 'Long 7x', 'Long+', 'XLong', 'Auto']);
    const ok = await tx.setParam('Tx Power', 2);
    expect(ok).toMatchObject({ ok: true, param: { text: '100 mW', index: 2 } });
    expect(await tx.setParam('Tx Power', 9)).toMatchObject({ ok: false, message: 'invalid value' });
    expect(await tx.setParam('Bind Phrase', 'abc')).toMatchObject({ ok: false });
    expect((await tx.setParam('Bind Phrase', 'sik025')).param?.text).toBe('sik025');
    await link.close();
  }, 10000);

  it('parameter names as the firmware takes them: blanks dropped, so underscores are needed', async () => {
    const { link, tx } = await session();
    await tx.enterCommandMode();
    expect(await tx.command('p tx power = 2')).toContain('err: invalid parameter name');
    expect(await tx.command('p TX_POWER = 2')).toContain('Tx Power = 100 mW [2]');
    expect(await tx.command('p mode')).toContain('  6 = Long'); // no "=" lists the options too
    await link.close();
  }, 10000);

  it('several receivers: the number asked for is the number set, and Speed leaves Auto', async () => {
    const { link, tx } = await session();
    await tx.enterCommandMode();
    const list = (await tx.options('Rx Count')).list;
    expect(optionArg(list, 1)).toBe('2'); // option 1 is two receivers: sent as 1 it would be read as the name of option 0
    expect((await tx.setParam('Rx Count', optionArg(list, 1))).param).toMatchObject({ text: '2', index: 1 });
    expect((await tx.params()).find((p) => p.name === 'Mode')?.text).toBe('Long');
    expect(optionArg((await tx.options('Tx Ser Baudrate')).list, 1)).toBe(1);
    expect(optionArg(undefined, 3)).toBe(3);
    await link.close();
  }, 10000);

  it('EU region narrows the modes', async () => {
    const { link, tx } = await session();
    await tx.enterCommandMode();
    await tx.setParam('Region', 1);
    expect((await tx.options('Mode')).list?.map((o) => o.text)).toEqual(['Fast', 'Long', 'XLong', 'Auto']);
    await link.close();
  }, 10000);

  it('after pstore the Tx restarts into data mode, and +++ brings the CLI back', async () => {
    const { link, tx } = await session();
    await tx.enterCommandMode();
    await tx.setParam('Dyn Power', 0);
    expect(await tx.store()).toMatch(/parameters stored/);
    await new Promise((r) => setTimeout(r, 1500));
    expect(await tx.enterCommandMode()).toBe(true);
    expect((await tx.params()).find((p) => p.name === 'Dyn Power')?.text).toBe('off');
    await link.close();
  }, 15000);

  it('streams stats until stopped', async () => {
    const { link, tx } = await session();
    await tx.enterCommandMode();
    await tx.setParam('Region', 1);
    const got: LinkStats[] = [];
    await tx.startStats((s) => got.push(s));
    await new Promise((r) => setTimeout(r, 1300));
    await tx.stopStats();
    expect(got.length).toBeGreaterThanOrEqual(2);
    expect(got[0].ccaBusy).toBeDefined();
    const n = got.length;
    await new Promise((r) => setTimeout(r, 700));
    expect(got.length).toBe(n);
    await link.close();
  }, 10000);
});

describe('the 2.0 commands on the demo Tx', () => {
  it('link key and custom plan', async () => {
    const { link, tx } = await session();
    await tx.enterCommandMode();
    expect(await tx.linkKey()).toBe(false);
    expect((await tx.setLinkKey('00ff'.repeat(16))).ok).toBe(true);
    expect(await tx.linkKey()).toBe(true);
    expect(await tx.setLinkKey('zz')).toMatchObject({ ok: false, message: '64 hex digits, or none' });
    expect((await tx.setLinkKey('none')).ok).toBe(true);
    expect(await tx.linkKey()).toBe(false);
    expect(await tx.customPlan()).toMatchObject({ centreKHz: 869525, spanKHz: 250, lbt: true, maxDbm: 27 });
    const r = await tx.setCustomPlan({ centreKHz: 869500, spanKHz: 300, lbt: false, maxDbm: 20 });
    expect(r.ok).toBe(true);
    expect(r.plan).toMatchObject({ centreKHz: 869500, spanKHz: 300, lbt: false, maxDbm: 20, bwKHz: 250 });
    expect(await tx.setCustomPlan({ centreKHz: 1, spanKHz: 300, lbt: false, maxDbm: 20 })).toMatchObject({ ok: false });
    expect(await tx.setCustomPlan({ centreKHz: 869500, spanKHz: 1100, lbt: false, maxDbm: 20 })).toMatchObject({ ok: false });
    await link.close();
  }, 10000);
});
