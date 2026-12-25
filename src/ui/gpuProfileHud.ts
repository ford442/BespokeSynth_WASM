import { formatGpuPassTimings, type GpuPassTimings } from '../gpuProfile';

/** Fixed overlay with the GPU pass timings, shown for `?gpuProfile=1`. */
export function setupGpuProfileHud(getTimings: () => GpuPassTimings): { stop: () => void } {
  let hud = document.getElementById('gpuProfileHud');
  if (!hud) {
    hud = document.createElement('div');
    hud.id = 'gpuProfileHud';
    hud.className = 'gpu-profile-hud';
    document.body.appendChild(hud);
  }
  const update = () => {
    hud.textContent = formatGpuPassTimings(getTimings());
  };
  update();
  const timer = window.setInterval(update, 250);
  return {
    stop: () => clearInterval(timer),
  };
}
