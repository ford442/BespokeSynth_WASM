// TEMPORARY: find launch settings under which the CI runner keeps its WebGPU device. Removed before merge.
import { spawn } from 'node:child_process';
import { chromium } from '@playwright/test';

const base = ['--enable-unsafe-webgpu', '--use-webgpu-adapter=swiftshader'];
const vulkan = ['--enable-features=Vulkan', '--use-vulkan=swiftshader', '--use-angle=vulkan'];
const variants = {
  current: { args: [...base, ...vulkan] },
  newHeadless: { channel: 'chromium', args: [...base, ...vulkan] },
  headed: { headless: false, args: [...base, ...vulkan] },
  noVulkanCompositor: { args: base },
  angleSwiftshader: { args: [...base, '--use-angle=swiftshader'] },
  unsafeSwiftshader: { args: [...base, ...vulkan, '--enable-unsafe-swiftshader', '--disable-vulkan-surface'] },
};

const server = spawn('node', ['scripts/e2e-static-server.js', '9877'], { stdio: 'ignore' });
await new Promise((r) => setTimeout(r, 1500));
for (const [name, options] of Object.entries(variants)) {
  const stderr = [];
  let browser;
  try {
    browser = await chromium.launch({
      ...options,
      logger: { isEnabled: () => true, log: (_n, _s, message) => stderr.push(String(message)) },
    });
    const page = await browser.newPage();
    const lost = [];
    page.on('console', (m) => /device lost|error/i.test(m.text()) && lost.push(m.text().slice(0, 200)));
    await page.goto('http://localhost:9877/?renderer=webgpu&recover=0');
    await page.waitForTimeout(6000);
    const backend = await page.evaluate(() => window.__bespoke?.getRendererBackend());
    console.log(`=== ${name}: backend=${backend} ${JSON.stringify(lost.slice(0, 4))}`);
  } catch (error) {
    console.log(`=== ${name}: ${String(error).slice(0, 300)}`);
  }
  for (const line of stderr.filter((l) => /ERROR|SharedImage|vulkan|dawn/i.test(l)).slice(0, 12)) console.log(line.slice(0, 300));
  await browser?.close();
}
server.kill();
