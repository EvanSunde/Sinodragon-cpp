// A shared animation clock, ticking at about 30 fps while the tab is visible.
export const clock = $state({ t: 0 });
const start = performance.now();
let last = 0;
function tick(now) {
  if (now - last > 32) {
    last = now;
    clock.t = (now - start) / 1000;
  }
  requestAnimationFrame(tick);
}
requestAnimationFrame(tick);
