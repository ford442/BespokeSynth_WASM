/**
 * Whether the page should bring back the last session's work. A URL that names what to open - a
 * share link, `?patch=`, a render-test scene - means "this, not what was open before"; `?recover=0`
 * (also used by tests that rely on a reload starting clean) turns the snapshot off entirely.
 */
export function recoveryRequested(search: string, hash: string): boolean {
  const params = new URLSearchParams(search);
  const recover = params.get('recover')?.toLowerCase();
  if (recover === '0' || recover === 'false' || recover === 'off') return false;
  if (params.has('patch') || params.has('renderTest')) return false;
  if (new URLSearchParams(hash.replace(/^#/, '')).has('p')) return false;
  return true;
}

/** Whether the always-on recovery snapshot is written at all (`?recover=0` disables it). */
export function recoveryEnabled(search: string): boolean {
  const recover = new URLSearchParams(search).get('recover')?.toLowerCase();
  return !(recover === '0' || recover === 'false' || recover === 'off');
}
