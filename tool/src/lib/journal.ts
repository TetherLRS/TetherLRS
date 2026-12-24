// What the tool said since it started, with the time, for the report: the footer's status, the errors, the Firmware
// page's log. Kept in memory only.

export interface Note {
  at: number; // Date.now()
  text: string;
}

export const JOURNAL_MAX = 400;

const notes: Note[] = [];

export function note(text: string): void {
  if (!text) return;
  notes.push({ at: Date.now(), text });
  if (notes.length > JOURNAL_MAX) notes.splice(0, notes.length - JOURNAL_MAX);
}

export const journal = (): readonly Note[] => notes;
