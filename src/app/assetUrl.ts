// Replaced by webpack with a hash of the WASM and audio assets copied into this build.
declare const __BESPOKE_ASSET_VERSION__: string;

export function versionedAssetUrl(path: string, base: string, version?: string): string {
  const url = new URL(path, base);
  const revision = version ?? (typeof __BESPOKE_ASSET_VERSION__ === 'undefined' ? '' : __BESPOKE_ASSET_VERSION__);
  if (revision) url.searchParams.set('v', revision);
  return url.href;
}
