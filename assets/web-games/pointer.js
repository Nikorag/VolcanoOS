// No mouse pointer over web games, until somebody moves a mouse (some games can only be played with one).
// A stylesheet of the page's own is used, not an element, so that a game's framework never finds a stranger in its page.
(() => {
  const sheet = new CSSStyleSheet();
  const hide = () => sheet.replaceSync('*, *::before, *::after { cursor: none !important; }');
  let timer = 0;
  hide();
  document.adoptedStyleSheets = [...document.adoptedStyleSheets, sheet];
  const show = (e) => {
    // The browser also sends moves of its own, that go nowhere, when the page changes under the pointer.
    if (!e.isTrusted || (e.type === 'mousemove' && !e.movementX && !e.movementY)) return;
    if (!timer) sheet.replaceSync('');
    clearTimeout(timer);
    timer = setTimeout(() => { timer = 0; hide(); }, 2500);
  };
  for (const type of ['mousemove', 'mousedown', 'wheel']) window.addEventListener(type, show, { capture: true, passive: true });
})();
