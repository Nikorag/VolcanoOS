// The controller works as a mouse here. Says how, along the top edge, out of the way of clicks.
(() => {
  const names = {
    playstation: ['Cross', 'Square', 'Circle', 'Triangle', 'Options'],
    nintendo: ['B', 'Y', 'A', 'X', '+'],
  }[globalThis.volcanoPad] || ['A', 'X', 'B', 'Y', 'Menu'];
  const does = ['Click', 'Right click', 'Back', 'Keyboard', 'Close'];
  const host = document.createElement('div');
  const root = host.attachShadow({ mode: 'closed' });
  const sheet = new CSSStyleSheet();
  sheet.replaceSync(`
    :host { all: initial; position: fixed; inset: 0 0 auto 0; z-index: 2147483647; pointer-events: none; display: flex; justify-content: center; }
    p { margin: 10px; padding: 8px 18px; border-radius: 999px; background: rgba(20, 16, 15, .88); color: #f4ebe6; font: 500 17px/1.4 "Liberation Sans", sans-serif; }
    b { color: #ff9a5c; margin-left: 16px; } b:first-child { margin-left: 0; }`);
  root.adoptedStyleSheets = [sheet];
  const p = document.createElement('p');
  const add = (key, what) => {
    const b = document.createElement('b');
    b.textContent = key;
    p.append(b, ' ' + what);
  };
  add('Left stick', 'Move');
  add('Right stick', 'Scroll');
  names.forEach((n, i) => add(n, does[i]));
  root.append(p);
  document.documentElement.append(host);
})();
