// Lets the unit tests import application modules the way webpack does: relative specifiers without a
// file extension. Node's strip-types mode resolves only exact file names, so a missing extension on
// a relative import falls back to `.ts`. Loaded with `node --import ./tests/unit/support/ts-resolve.mjs`.
import { register } from 'node:module';

register('./ts-resolve-hooks.mjs', import.meta.url);
