// The tests' clock: it goes to the next timer at once, so a wait of a second takes none, and a busy machine or a slow CI
// one changes nothing in what they see
import { beforeEach, vi } from 'vitest';

beforeEach(() => {
  vi.useFakeTimers();
  vi.setTimerTickMode('nextTimerAsync');
});
