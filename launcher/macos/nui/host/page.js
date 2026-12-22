// Put first into every resource page (WKUserScript at document start). The Mac counterpart of the SHIM in
// VI:MP's cli/src/nui.rs: FiveM's GetParentResourceName() and invokeNative('openUrl'), callbacks through
// fetch / XMLHttpRequest, errors to the client log. The pages here are nui://<resource>/<file>, so that
// scheme needs no rewriting and https://cfx-nui-<resource>/ addresses are turned into it.
//
// The second half gives the page the keys and the mouse the game took out of its own queue for it (VI:MP's
// in-game mode). The page's window is never the key window, so the keyboard is given to the page here
// rather than by AppKit: the events a page listens for, and what a key does in a text field.
(function () {
  var R = __RES__, RL = R.toLowerCase(), H = window.webkit.messageHandlers.vimp, pend = {}, seq = 1;
  function tell(o) { try { H.postMessage(o); } catch (e) {} }
  window.GetParentResourceName = function () { return R; };
  window.invokeNative = function (t, a) { if (t === 'openUrl' && typeof a === 'string') tell({ t: 'open', url: a }); };
  function ready() { setTimeout(function () { tell({ t: 'ready' }); }, 0); }
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', ready, { once: true }); else ready();
  function post(res, name, body) {
    return new Promise(function (ok) {
      var id = seq++; pend[id] = ok;
      tell({ t: 'call', id: id, res: res, name: name, body: body == null ? '{}' : String(body) });
    });
  }

  // ---- errors to the client log, at most 10 every 2 s --------------------------------------------------
  var logN = 0, logT = Date.now();
  function sendLog(m, stack) {
    try {
      var now = Date.now(); if (now - logT > 2000) { logT = now; logN = 0; } if (++logN > 10) return;
      var o = { t: 'log', msg: String(m).slice(0, 512) }; if (stack !== undefined) o.stack = String(stack).slice(0, 2048);
      tell(o);
    } catch (e) {}
  }
  window.addEventListener('error', function (e) {
    sendLog((e.message || 'error') + (e.filename ? ' @ ' + e.filename + ':' + e.lineno : ''), e.error && e.error.stack || '');
  });
  window.addEventListener('unhandledrejection', function (e) {
    var r = e.reason; sendLog('unhandled rejection: ' + (r && r.stack || r && r.message || r), r && r.stack || '');
  });
  var CE = console.error;
  if (CE) console.error = function () {
    try {
      var a = [];
      for (var i = 0; i < arguments.length; i++) a.push(typeof arguments[i] === 'string' ? arguments[i] : (arguments[i] && arguments[i].message) || String(arguments[i]));
      sendLog(a.join(' '));
    } catch (e) {}
    return CE.apply(console, arguments);
  };

  // ---- addresses ---------------------------------------------------------------------------------------
  function rw(u) {
    if (typeof u !== 'string') return u;
    var m = u.match(/^https?:\/\/cfx-nui-([A-Za-z0-9_-]+)\/(.*)$/i);
    return m ? 'nui://' + m[1].toLowerCase() + '/' + m[2] : u;
  }
  function rwCss(v) {
    return typeof v === 'string' && /cfx-nui-/i.test(v)
      ? v.replace(/https?:\/\/cfx-nui-([A-Za-z0-9_-]+)\//gi, function (_, h) { return 'nui://' + h.toLowerCase() + '/'; }) : v;
  }
  // A callback: https://<resource>/<name> with any method, or the page's own origin
  // (https://cfx-nui-<resource>/ on Windows, nui://<resource>/ here) with a method that sends something.
  function cb(u, m) {
    try {
      var x = new URL(String(u), location.href), h = x.hostname.toLowerCase(), p = x.protocol;
      var meth = String(m || 'GET').toUpperCase(), reads = meth === 'GET' || meth === 'HEAD' || meth === 'OPTIONS';
      if (p === 'nui:') { if (reads) return null; }
      else if (p !== 'https:' && p !== 'http:') return null;
      else if (h.indexOf('cfx-nui-') === 0) { if (reads) return null; h = h.slice(8); }
      else if (h.indexOf('.') >= 0 || h === 'localhost') return null;
      var name = decodeURIComponent(x.pathname.replace(/^\//, '')); if (!name) return null;
      return [h === RL ? R : h, name];
    } catch (e) {}
    return null;
  }
  function readBody(b) {
    if (b == null) return Promise.resolve('{}');
    if (typeof b === 'string') return Promise.resolve(b);
    if (typeof URLSearchParams !== 'undefined' && b instanceof URLSearchParams) return Promise.resolve(b.toString());
    if (typeof FormData !== 'undefined' && b instanceof FormData) { var o = {}; b.forEach(function (v, k) { o[k] = v; }); return Promise.resolve(JSON.stringify(o)); }
    if (typeof Blob !== 'undefined' && b instanceof Blob) return b.text();
    if (typeof ArrayBuffer !== 'undefined' && (b instanceof ArrayBuffer || ArrayBuffer.isView(b))) { try { return Promise.resolve(new TextDecoder().decode(b)); } catch (e) {} }
    return Promise.resolve(String(b));
  }
  function resp(t) {
    if (t == null || t === '') t = '{}';
    return new Response(t, { status: 200, headers: { 'Content-Type': 'application/json; charset=UTF-8' } });
  }
  var F = window.fetch;
  window.fetch = function (u, o) {
    var isReq = u && typeof u === 'object' && typeof u.url === 'string';
    var url = rw(isReq ? u.url : typeof u === 'string' ? u : String(u));
    var meth = (o && o.method) || (isReq && u.method) || 'GET';
    var c = cb(url, meth);
    if (!c) {
      if (isReq) { if (url !== u.url) return F.call(this, new Request(url, u), o); return F.apply(this, arguments); }
      return F.call(this, url, o);
    }
    var sig = (o && o.signal) || (isReq && u.signal);
    if (sig && sig.aborted) return Promise.reject(new DOMException('The operation was aborted.', 'AbortError'));
    var bp = (o && o.body != null) ? readBody(o.body)
      : (isReq && meth.toUpperCase() !== 'GET' && meth.toUpperCase() !== 'HEAD' ? u.clone().text().then(function (t) { return t || '{}'; }) : Promise.resolve('{}'));
    return bp.then(function (b) { return post(c[0], c[1], b); }).then(resp);
  };
  var X = window.XMLHttpRequest.prototype, O = X.open, S = X.send, HD = X.setRequestHeader;
  X.open = function (m, u) {
    this.__vm = m || 'GET'; var ru = rw(typeof u === 'string' ? u : String(u)); this.__vu = ru; this.__v = cb(ru, this.__vm);
    if (!this.__v) { var a = Array.prototype.slice.call(arguments); a[1] = ru; return O.apply(this, a); }
  };
  X.setRequestHeader = function () { if (!this.__v) return HD.apply(this, arguments); };
  X.send = function (b) {
    var t = this; if (!t.__v) return S.apply(t, arguments);
    readBody(b).then(function (body) { return post(t.__v[0], t.__v[1], body); }).then(function (r) {
      var rt = t.responseType || '', rv = r;
      if (rt === 'json') { try { rv = JSON.parse(r); } catch (e) { rv = null; } }
      else if (rt === 'arraybuffer') { try { rv = new TextEncoder().encode(r).buffer; } catch (e) {} }
      else if (rt === 'blob') { rv = new Blob([r], { type: 'application/json; charset=UTF-8' }); }
      Object.defineProperty(t, 'readyState', { value: 4, configurable: true });
      Object.defineProperty(t, 'status', { value: 200, configurable: true });
      Object.defineProperty(t, 'statusText', { value: 'OK', configurable: true });
      Object.defineProperty(t, 'response', { value: rv, configurable: true });
      Object.defineProperty(t, 'responseURL', { value: t.__vu || '', configurable: true });
      if (rt === '' || rt === 'text') Object.defineProperty(t, 'responseText', { value: r, configurable: true });
      t.getResponseHeader = function (k) { return String(k).toLowerCase() === 'content-type' ? 'application/json; charset=UTF-8' : null; };
      t.getAllResponseHeaders = function () { return 'content-type: application/json; charset=UTF-8\r\n'; };
      ['readystatechange', 'load', 'loadend'].forEach(function (ev) { t.dispatchEvent(new Event(ev)); });
    });
  };
  function wrapProp(C, k, fn) {
    try {
      var d = Object.getOwnPropertyDescriptor(C.prototype, k); if (!d || !d.set) return;
      Object.defineProperty(C.prototype, k, { configurable: true, enumerable: d.enumerable, get: d.get, set: function (v) { d.set.call(this, fn(v)); } });
    } catch (e) {}
  }
  [window.HTMLImageElement, window.HTMLMediaElement, window.HTMLScriptElement, window.HTMLSourceElement, window.HTMLIFrameElement]
    .forEach(function (c) { if (c) wrapProp(c, 'src', rw); });
  if (window.HTMLLinkElement) wrapProp(window.HTMLLinkElement, 'href', rw);
  if (window.Audio) { var OA = window.Audio; window.Audio = function (u) { return u === undefined ? new OA() : new OA(rw(u)); }; window.Audio.prototype = OA.prototype; }
  var SA = Element.prototype.setAttribute;
  Element.prototype.setAttribute = function (k, v) {
    var kl = String(k).toLowerCase();
    if (kl === 'src' || kl === 'href' || kl === 'poster') v = rw(v); else if (kl === 'style') v = rwCss(v);
    return SA.call(this, k, v);
  };
  if (window.CSSStyleDeclaration) {
    if (CSSStyleDeclaration.prototype.setProperty) {
      var SP = CSSStyleDeclaration.prototype.setProperty;
      CSSStyleDeclaration.prototype.setProperty = function (p, v, pr) { return SP.call(this, p, rwCss(v), pr); };
    }
    wrapProp(CSSStyleDeclaration, 'backgroundImage', rwCss);
    wrapProp(CSSStyleDeclaration, 'background', rwCss);
  }

  // ---- what the native side calls ----------------------------------------------------------------------
  var N = {};
  Object.defineProperty(window, '__vimpNui', { value: N });
  N.reply = function (id, text) { var fn = pend[id]; delete pend[id]; if (fn) fn(text); };
  N.message = function (data) { window.dispatchEvent(new MessageEvent('message', { data: data })); };

  // Windows virtual keys with a name of their own: [key, code]. keyCode is the virtual key, as in Chromium.
  var KEYS = {
    8: ['Backspace', 'Backspace'], 9: ['Tab', 'Tab'], 13: ['Enter', 'Enter'], 16: ['Shift', 'ShiftLeft'], 17: ['Control', 'ControlLeft'],
    18: ['Alt', 'AltLeft'], 19: ['Pause', 'Pause'], 20: ['CapsLock', 'CapsLock'], 27: ['Escape', 'Escape'], 32: [' ', 'Space'],
    33: ['PageUp', 'PageUp'], 34: ['PageDown', 'PageDown'], 35: ['End', 'End'], 36: ['Home', 'Home'], 37: ['ArrowLeft', 'ArrowLeft'],
    38: ['ArrowUp', 'ArrowUp'], 39: ['ArrowRight', 'ArrowRight'], 40: ['ArrowDown', 'ArrowDown'], 45: ['Insert', 'Insert'],
    46: ['Delete', 'Delete'], 91: ['Meta', 'MetaLeft'], 92: ['Meta', 'MetaRight'], 93: ['ContextMenu', 'ContextMenu'],
    106: ['*', 'NumpadMultiply'], 107: ['+', 'NumpadAdd'], 109: ['-', 'NumpadSubtract'], 110: ['.', 'NumpadDecimal'],
    111: ['/', 'NumpadDivide'], 144: ['NumLock', 'NumLock'], 160: ['Shift', 'ShiftLeft'], 161: ['Shift', 'ShiftRight'],
    162: ['Control', 'ControlLeft'], 163: ['Control', 'ControlRight'], 164: ['Alt', 'AltLeft'], 165: ['Alt', 'AltRight'],
    186: [';', 'Semicolon'], 187: ['=', 'Equal'], 188: [',', 'Comma'], 189: ['-', 'Minus'], 190: ['.', 'Period'], 191: ['/', 'Slash'],
    192: ['`', 'Backquote'], 219: ['[', 'BracketLeft'], 220: ['\\', 'Backslash'], 221: [']', 'BracketRight'], 222: ["'", 'Quote']
  };
  function keyInfo(vk, ch, mods) {
    var k = KEYS[vk], key, code;
    if (k) { key = k[0]; code = k[1]; }
    else if (vk >= 65 && vk <= 90) { code = 'Key' + String.fromCharCode(vk); key = String.fromCharCode(mods & 8 ? vk : vk + 32); }
    else if (vk >= 48 && vk <= 57) { code = 'Digit' + (vk - 48); key = String(vk - 48); }
    else if (vk >= 96 && vk <= 105) { code = 'Numpad' + (vk - 96); key = String(vk - 96); }
    else if (vk >= 112 && vk <= 135) { code = 'F' + (vk - 111); key = code; }
    else { key = 'Unidentified'; code = ''; }
    if (ch >= 32 && ch !== 127 && key.length === 1) key = String.fromCharCode(ch);  // what the keyboard layout gives
    return [key, code];
  }
  function flags(mods) { return { altKey: !!(mods & 1), ctrlKey: !!(mods & 2), metaKey: !!(mods & 4), shiftKey: !!(mods & 8) }; }
  function keyEvent(type, vk, key, code, mods, rep) {
    var o = flags(mods); o.key = key; o.code = code; o.bubbles = true; o.cancelable = true; o.composed = true; o.repeat = !!rep; o.view = window;
    var e = new KeyboardEvent(type, o), n = type !== 'keypress' ? vk : key === 'Enter' ? 13 : key.charCodeAt(0);
    ['keyCode', 'which'].forEach(function (p) { Object.defineProperty(e, p, { get: function () { return n; } }); });
    if (type === 'keypress') Object.defineProperty(e, 'charCode', { get: function () { return n; } });
    return e;
  }
  function target() { var a = document.activeElement; return a && a !== document.body ? a : (document.body || document.documentElement); }
  function editable(t) {
    if (!t) return false;
    if (t.isContentEditable) return true;
    if (t.readOnly || t.disabled) return false;
    if (t.tagName === 'TEXTAREA') return true;
    return t.tagName === 'INPUT' && ['text', 'search', 'url', 'tel', 'password', 'email', 'number', ''].indexOf((t.getAttribute('type') || '').toLowerCase()) >= 0;
  }
  function pressable(t) {
    if (!t || t.disabled) return false;
    if (t.tagName === 'BUTTON' || t.tagName === 'A' || t.tagName === 'SUMMARY') return true;
    if (t.tagName === 'INPUT') return ['button', 'submit', 'reset', 'checkbox', 'radio'].indexOf((t.type || '').toLowerCase()) >= 0;
    return t.getAttribute && t.getAttribute('role') === 'button';
  }
  function caret(t, vk, shift) {
    try {
      if (typeof t.selectionStart === 'number') {
        var s = t.selectionStart, e = t.selectionEnd, n = t.value.length, back = t.selectionDirection === 'backward', pos = back ? s : e;
        if (vk === 37) pos = shift || s === e ? Math.max(0, pos - 1) : s;
        else if (vk === 39) pos = shift || s === e ? Math.min(n, pos + 1) : e;
        else if (vk === 36 || vk === 38) pos = 0;
        else pos = n;
        if (!shift) return t.setSelectionRange(pos, pos);
        var anchor = back ? e : s;
        return t.setSelectionRange(Math.min(anchor, pos), Math.max(anchor, pos), pos < anchor ? 'backward' : 'forward');
      }
      var how = { 37: ['backward', 'character'], 39: ['forward', 'character'], 38: ['backward', 'line'], 40: ['forward', 'line'],
                  36: ['backward', 'lineboundary'], 35: ['forward', 'lineboundary'] }[vk];
      getSelection().modify(shift ? 'extend' : 'move', how[0], how[1]);
    } catch (e) {}
  }
  function tab(back) {
    var list = [].slice.call(document.querySelectorAll('a[href],button,input,select,textarea,[tabindex]')).filter(function (el) {
      return el.tabIndex >= 0 && !el.disabled && el.getClientRects().length;
    });
    if (!list.length) return;
    var i = list.indexOf(document.activeElement);
    list[back ? (i <= 0 ? list.length - 1 : i - 1) : (i < 0 || i === list.length - 1 ? 0 : i + 1)].focus();
  }
  // What the key does when the page let it through.
  function act(t, vk, mods) {
    var shift = !!(mods & 8), command = !!(mods & 2) || !!(mods & 4);
    if (vk === 9) return tab(shift);
    if (editable(t)) {
      if (vk === 8) return document.execCommand('delete');
      if (vk === 46) return document.execCommand('forwardDelete');
      if (vk >= 35 && vk <= 40) return caret(t, vk, shift);
      if (command && vk === 65) return t.select ? t.select() : document.execCommand('selectAll');
      if (vk === 13) {
        if (t.tagName === 'TEXTAREA' || t.isContentEditable) return document.execCommand('insertLineBreak');
        if (t.form) return t.form.requestSubmit ? t.form.requestSubmit() : t.form.submit();
      }
    } else if (vk === 13 && pressable(t)) t.click();
  }
  var typing = true;  // the last key down was let through: its character may be typed
  // `code`: the physical key, from the scan code the game saw. Empty when it has none.
  N.key = function (down, vk, ch, mods, rep, code) {
    var i = keyInfo(vk, ch, mods); if (code) i[1] = code;
    var t = target(), go = t.dispatchEvent(keyEvent(down ? 'keydown' : 'keyup', vk, i[0], i[1], mods, rep));
    if (down) { typing = go; if (go) act(t, vk, mods); }
    else if (go && vk === 32 && pressable(t)) t.click();
  };
  N.text = function (s, mods) {
    if (!typing) return;
    var t = target(), enter = s === '\r';
    // Enter's character is only how a page sees `keypress` for it: the key itself already did its work.
    if (!t.dispatchEvent(keyEvent('keypress', 0, enter ? 'Enter' : s, '', mods, false)) || enter) return;
    if (editable(t)) document.execCommand('insertText', false, s);
  };
  function mouseInit(x, y, button, buttons, mods) {
    var o = flags(mods); o.bubbles = true; o.cancelable = true; o.composed = true; o.view = window;
    o.clientX = x; o.clientY = y; o.screenX = x; o.screenY = y; o.button = button; o.buttons = buttons;
    return o;
  }
  // The buttons that are not the left one. The left one and the motion arrive as real mouse events.
  N.button = function (down, x, y, button, buttons, mods) {
    var t = document.elementFromPoint(x, y) || document.documentElement, o = mouseInit(x, y, button, buttons, mods);
    var p = mouseInit(x, y, button, buttons, mods); p.pointerId = 1; p.pointerType = 'mouse'; p.isPrimary = true;
    t.dispatchEvent(new PointerEvent(down ? 'pointerdown' : 'pointerup', p));
    t.dispatchEvent(new MouseEvent(down ? 'mousedown' : 'mouseup', o));
    if (!down) t.dispatchEvent(new MouseEvent(button === 2 ? 'contextmenu' : 'auxclick', o));
  };
  N.wheel = function (x, y, dx, dy, mods) {
    var t = document.elementFromPoint(x, y) || document.documentElement, o = mouseInit(x, y, 0, 0, mods);
    o.deltaX = dx; o.deltaY = dy; o.deltaMode = 0;
    if (!t.dispatchEvent(new WheelEvent('wheel', o))) return;
    for (var n = t; n && n !== document; n = n.parentNode || n.host) {
      if (n.nodeType !== 1) continue;
      var cs = getComputedStyle(n), before;
      if (dy && /auto|scroll/.test(cs.overflowY) && n.scrollHeight > n.clientHeight) { before = n.scrollTop; n.scrollTop += dy; if (n.scrollTop !== before) return; }
      if (dx && /auto|scroll/.test(cs.overflowX) && n.scrollWidth > n.clientWidth) { before = n.scrollLeft; n.scrollLeft += dx; if (n.scrollLeft !== before) return; }
    }
    window.scrollBy(dx, dy);
  };
})();
