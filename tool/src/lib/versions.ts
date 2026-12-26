// The versions of the radios (v1.0.3, v2.0-RC1) and of this tool (2.0.0-rc.1): the same numbers written two ways.

// [major, minor, patch, candidate]; a release comes after its candidates
function parts(v: string): number[] {
  const m = /^v?(\d+)\.(\d+)(?:\.(\d+))?(?:-rc\.?(\d+))?$/i.exec(v);
  return m ? [+m[1], +m[2], +(m[3] ?? 0), +(m[4] ?? Infinity)] : [];
}

// false when one of them cannot be read
export function isNewer(a: string, b: string): boolean {
  const x = parts(a);
  const y = parts(b);
  const i = x.findIndex((n, k) => n !== y[k]);
  return x[i] > y[i];
}

// NaN when it cannot be read: equal to nothing, above nothing
export const major = (v = ''): number => Number(/^v?(\d+)\./.exec(v)?.[1]);
