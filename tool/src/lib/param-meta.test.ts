import { describe, expect, it } from 'vitest';
import { modeName, parseParamLine } from './device/cli-parse';
import { choicesOf, paramHidden, paramSection } from './param-meta';

const line = (l: string) => parseParamLine(l)!;

describe('which parameters the page shows', () => {
  it('hides what the hardware fixes or lacks, shows the rest', () => {
    expect(paramHidden(line('  Tx Diversity = antenna1 [1](unchangeable)'))).toBe(true);
    expect(paramHidden(line('  Tx Buzzer = - (unavailable)'))).toBe(true);
    expect(paramHidden(line('  Tx Buzzer = LP [1]'))).toBe(false);
    expect(paramHidden(line('  Rx Ser Baudrate = 115200 [1]'))).toBe(false);
    expect(paramHidden(line('  Rx Mav Coalesce = off [0]'))).toBe(false);
  });

  it('puts the rest in link, ground and air', () => {
    expect(paramSection('Region')).toBe('link');
    expect(paramSection('Tx Ser Port2')).toBe('ground');
    expect(paramSection('Rx Snd RadioStat')).toBe('air');
    expect(paramSection('Rx Test')).toBe('advanced');
    expect(paramSection('Rx Count')).toBe('advanced');
    expect(paramSection('Rx Slot')).toBe('advanced');
  });
});

describe('the speeds as the list shows them', () => {
  const opt = (...o: [number, string][]) => o.map(([index, text]) => ({ index, text }));

  it('come with what each carries', () => {
    const free = opt([2, 'Fast+'], [4, 'Fast'], [5, 'Medium'], [6, 'Long'], [9, 'Long+'], [10, 'XLong'], [12, 'Auto']);
    expect(choicesOf('Mode', free)).toEqual(
      opt([2, 'Fast+ · 9.2 kB/s, telemetry 25'], [4, 'Fast · 4.1 kB/s, telemetry 11'], [5, 'Medium · 2.6 kB/s, telemetry 6.9'], [6, 'Long · 1.5 kB/s, telemetry 4.2'], [9, 'Long+ · 1.4 kB/s, telemetry 3.7'], [10, 'XLong · 0.7 kB/s, telemetry 1.8'], [12, 'Auto']),
    );
    expect(choicesOf('Mode', opt([0, 'Turbo+'], [1, 'Turbo']))).toEqual(opt([0, 'Turbo+ · 19.7 kB/s, telemetry 53'], [1, 'Turbo · 11.2 kB/s, telemetry 30']));
  });

  it("tell the EU's from the others of the same name by their rate", () => {
    expect(choicesOf('Mode', opt([4, 'Fast'], [8, 'Long'], [11, 'XLong']))).toEqual(opt([4, 'Fast · 4.1 kB/s, telemetry 11'], [8, 'Long · 1.5 kB/s, telemetry 4.0'], [11, 'XLong · 0.1 kB/s, telemetry 0.4']));
  });

  it('are left as they are for a 1.0 radio, where the numbers mean others', () => {
    const l = opt([0, '50 Hz'], [1, '31 Hz'], [10, 'auto']);
    expect(choicesOf('Mode', l)).toEqual(l);
    expect([modeName(0, 'v1.0.1'), modeName(0, 'v2.0-dev'), modeName(6), modeName(20)]).toEqual(['50 Hz', 'Turbo+', 'Long', '20']);
  });

  it('leave every other list as it is', () => {
    const l = opt([1, '1 Hz'], [0, 'off']);
    expect(choicesOf('Tx Snd RadioStat', l)).toBe(l);
  });
});
