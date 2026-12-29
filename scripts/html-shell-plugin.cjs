'use strict';

const fs = require('fs');

const NAME = 'HtmlShellPlugin';

/**
 * Writes index.html from a template: fills the `{{name}}` placeholders, drops comments and adds the
 * `main` entry's scripts to the end of <body>. It replaces html-webpack-plugin, whose dependencies
 * carried open advisories and of which this is all the app used.
 */
class HtmlShellPlugin {
  /**
   * @param {{ template: string, values: Record<string, string | (() => string)> }} options `template`
   *   is an absolute path; every value fills the placeholder of its name, as HTML. A function is
   *   called on every build.
   */
  constructor({ template, values }) {
    this.template = template;
    this.values = values;
  }

  apply(compiler) {
    const { Compilation, sources, WebpackError } = compiler.webpack;
    compiler.hooks.thisCompilation.tap(NAME, (compilation) => {
      // Early enough for realContentHash to rewrite the script names if it changes them.
      compilation.hooks.processAssets.tap({ name: NAME, stage: Compilation.PROCESS_ASSETS_STAGE_OPTIMIZE_INLINE }, () => {
        compilation.fileDependencies.add(this.template);
        const template = fs.readFileSync(this.template, 'utf8');
        const unknown = new Set();
        const filled = template
          .replace(/<!--[\s\S]*?-->/g, '')
          .replace(/\{\{(\w+)\}\}/g, (placeholder, name) => {
            if (Object.hasOwn(this.values, name)) {
              const value = this.values[name];
              return typeof value === 'function' ? value() : value;
            }
            unknown.add(placeholder);
            return placeholder;
          });
        if (unknown.size > 0) {
          compilation.errors.push(new WebpackError(`${this.template}: no value for ${[...unknown].join(', ')}`));
        }
        const entry = compilation.entrypoints.get('main');
        const scripts = (entry ? entry.getFiles() : [])
          .filter((file) => file.endsWith('.js'))
          .map((file) => `<script defer src="${file}"></script>`)
          .join('');
        const html = filled.replace('</body>', () => `${scripts}\n</body>`);
        compilation.emitAsset('index.html', new sources.RawSource(html));
      });
    });
  }
}

module.exports = HtmlShellPlugin;
