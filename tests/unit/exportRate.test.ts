import assert from 'node:assert/strict';
import { exportSampleRate } from '../../src/samples/exportRate.ts';

// The export must default to the engine rate: samples are resampled to it and the sampler
// does not rate-convert, so a 44.1 kHz render of a 48 kHz engine plays them flat.
assert.equal(exportSampleRate({ _bespoke_get_sample_rate: () => 48000 }), 48000);
assert.equal(exportSampleRate({ _bespoke_get_sample_rate: () => 96000 }), 96000);
assert.equal(exportSampleRate({ _bespoke_get_sample_rate: () => 0 }), 44100);
