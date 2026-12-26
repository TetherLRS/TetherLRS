import { describe, expect, it } from 'vitest';
import { isNewer, major } from './versions';

describe('versions', () => {
  it('compares a radio release with the tool, whichever way they are written', () => {
    for (const [a, b] of [['v2.0', '1.0.3'], ['v2.0.1', '2.0.0'], ['v2.0', '2.0.0-rc.1'], ['v2.0-RC2', '2.0.0-rc.1'], ['v2.0-RC10', 'v2.0-RC9'], ['v2.10', '2.9.0'], ['v2.1-RC1', '2.0.3']]) {
      expect(isNewer(a, b), `${a} ${b}`).toBe(true);
      expect(isNewer(b, a), `${b} ${a}`).toBe(false);
    }
    expect(isNewer('v2.0-RC1', '2.0.0-rc.1')).toBe(false);
    expect(isNewer('v2.0', '2.0.0')).toBe(false);
  });

  it('says nothing about a version it cannot read', () => {
    expect(isNewer('v3.0-dev', '2.0.0')).toBe(false);
    expect(isNewer('', '2.0.0')).toBe(false);
    expect([major('v2.0-dev'), major('10.1.0'), major(undefined), major('x')]).toEqual([2, 10, undefined, undefined]);
  });
});
