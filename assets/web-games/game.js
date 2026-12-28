// Keeps the browser's own menus out of a game, and notes how smoothly it runs in logs/web.log.
(() => {
  window.addEventListener('contextmenu', (e) => e.preventDefault(), { capture: true });
  if (window !== window.top) return;
  const gpu = () => {
    try {
      const gl = document.createElement('canvas').getContext('webgl');
      const info = gl.getExtension('WEBGL_debug_renderer_info');
      const name = gl.getParameter(info ? info.UNMASKED_RENDERER_WEBGL : gl.RENDERER);
      gl.getExtension('WEBGL_lose_context')?.loseContext();
      return name;
    } catch {
      return 'none';
    }
  };
  let known = false;
  // Three seconds out of every thirty: counting frames keeps the browser drawing them.
  const measure = () => {
    if (document.hidden) return;
    const start = performance.now();
    let frames = 0, last = start, worst = 0;
    const tick = (t) => {
      if (frames) worst = Math.max(worst, t - last);
      last = t;
      if (++frames && t - start < 3000) return void requestAnimationFrame(tick);
      if (!known) console.info(`[volcano] gpu: ${gpu()}, page ${innerWidth}x${innerHeight} at ${devicePixelRatio}`);
      known = true;
      console.info(`[volcano] ${Math.round((frames * 1000) / (t - start))} fps, longest frame ${Math.round(worst)} ms`);
    };
    requestAnimationFrame(tick);
  };
  setTimeout(measure, 8000);
  setInterval(measure, 30000);
})();
