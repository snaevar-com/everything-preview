/* Everything Preview viewer.
 * The native handler posts {type:"show", kind, ...} messages; this page renders them.
 * One page instance is reused for every preview, so keep teardown clean. */
(() => {
  "use strict";
  const $ = (s, r = document) => r.querySelector(s);
  const view = $("#view"), bar = $("#bar"), tools = $("#tools");
  const store = {
    get: (k, d) => { try { const v = localStorage.getItem(k); return v === null ? d : JSON.parse(v); } catch { return d; } },
    set: (k, v) => { try { localStorage.setItem(k, JSON.stringify(v)); } catch {} },
  };
  let cleanup = [];
  let current = null;
  // A file opened from inside a folder preview. `back` rebuilds the folder's "show" message.
  let nestSeq = 0, nestPending = null, back = null;

  // ------------------------------------------------------------------ helpers
  const esc = (s) => String(s).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" })[c]);
  const h = (tag, attrs = {}, ...kids) => {
    const e = document.createElement(tag);
    for (const [k, v] of Object.entries(attrs)) {
      if (v == null || v === false) continue;
      if (k === "html") e.innerHTML = v;
      else if (k.startsWith("on")) e.addEventListener(k.slice(2), v);
      else if (k === "style" && typeof v === "object") Object.assign(e.style, v);
      else e.setAttribute(k, v === true ? "" : v);
    }
    for (const c of kids.flat()) if (c != null) e.append(c);
    return e;
  };
  const fmtSize = (n) => {
    if (n == null) return "";
    if (n < 1024) return n + " B";
    const u = ["KB", "MB", "GB", "TB"]; let i = -1;
    do { n /= 1024; i++; } while (n >= 1024 && i < u.length - 1);
    return (n >= 100 ? n.toFixed(0) : n >= 10 ? n.toFixed(1) : n.toFixed(2)) + " " + u[i];
  };
  const fmtNum = (n) => n.toLocaleString();
  const fmtDate = (ms) => {
    if (!ms) return "";
    const d = new Date(ms), now = new Date();
    const opts = { month: "short", day: "numeric" };
    if (d.getFullYear() !== now.getFullYear()) opts.year = "numeric";
    return d.toLocaleDateString(undefined, opts) + ", " + d.toLocaleTimeString(undefined, { hour: "2-digit", minute: "2-digit" });
  };
  const fmtTime = (s) => {
    if (!isFinite(s)) return "0:00";
    s = Math.floor(s); const hh = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60), ss = s % 60;
    return (hh ? hh + ":" + String(m).padStart(2, "0") : m) + ":" + String(ss).padStart(2, "0");
  };
  const icon = (name) => {
    const p = {
      wrap: '<path d="M3 6h18M3 12h15a3 3 0 0 1 0 6h-4m0 0 2-2m-2 2 2 2M3 18h7"/>',
      sun: '<circle cx="12" cy="12" r="4"/><path d="M12 2v2m0 16v2M4.9 4.9l1.4 1.4m11.4 11.4 1.4 1.4M2 12h2m16 0h2M4.9 19.1l1.4-1.4M17.7 6.3l1.4-1.4"/>',
      moon: '<path d="M21 12.8A9 9 0 1 1 11.2 3a7 7 0 0 0 9.8 9.8z"/>',
      auto: '<circle cx="12" cy="12" r="9"/><path d="M12 3a9 9 0 0 0 0 18z" fill="currentColor"/>',
      play: '<path d="M7 4.5v15l13-7.5z" fill="currentColor" stroke="none"/>',
      pause: '<path d="M7 4h4v16H7zM13 4h4v16h-4z" fill="currentColor" stroke="none"/>',
      music: '<path d="M9 18V5l12-2v13"/><circle cx="6" cy="18" r="3"/><circle cx="18" cy="16" r="3"/>',
      folder: '<path d="M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z" fill="currentColor" stroke="none"/>',
      file: '<path d="M14 3H7a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V8z"/><path d="M14 3v5h5"/>',
      chev: '<path d="m6 9 6 6 6-6"/>',
      warn: '<path d="M12 9v4m0 4h.01M10.3 3.9 1.8 18a2 2 0 0 0 1.7 3h17a2 2 0 0 0 1.7-3L13.7 3.9a2 2 0 0 0-3.4 0z"/>',
      fit: '<path d="M4 9V5a1 1 0 0 1 1-1h4M15 4h4a1 1 0 0 1 1 1v4M20 15v4a1 1 0 0 1-1 1h-4M9 20H5a1 1 0 0 1-1-1v-4"/>',
      back10: '<path d="M3 12a9 9 0 1 0 3-6.7L3 8"/><path d="M3 3v5h5"/><text x="12" y="15.5" font-size="7.5" text-anchor="middle" fill="currentColor" stroke="none" font-family="Segoe UI" font-weight="700">10</text>',
      fwd10: '<path d="M21 12a9 9 0 1 1-3-6.7L21 8"/><path d="M21 3v5h-5"/><text x="12" y="15.5" font-size="7.5" text-anchor="middle" fill="currentColor" stroke="none" font-family="Segoe UI" font-weight="700">10</text>',
      vol: '<path d="M11 5 6 9H3v6h3l5 4z" fill="currentColor"/><path d="M15.5 8.5a5 5 0 0 1 0 7M18.5 5.5a9 9 0 0 1 0 13"/>',
      vollow: '<path d="M11 5 6 9H3v6h3l5 4z" fill="currentColor"/><path d="M15.5 8.5a5 5 0 0 1 0 7"/>',
      mute: '<path d="M11 5 6 9H3v6h3l5 4z" fill="currentColor"/><path d="m16 9 6 6m0-6-6 6"/>',
      loop: '<path d="M17 2l4 4-4 4"/><path d="M3 11V9a3 3 0 0 1 3-3h15M7 22l-4-4 4-4"/><path d="M21 13v2a3 3 0 0 1-3 3H3"/>',
      external: '<path d="M14 4h6v6M20 4l-9 9"/><path d="M18 14v5a1 1 0 0 1-1 1H5a1 1 0 0 1-1-1V7a1 1 0 0 1 1-1h5"/>',
      search: '<circle cx="11" cy="11" r="7"/><path d="m20 20-3.5-3.5"/>',
      up: '<path d="M12 19V5M5 12l7-7 7 7"/>',
      left: '<path d="M19 12H5M12 19l-7-7 7-7"/>',
      lock: '<rect x="5" y="11" width="14" height="10" rx="2"/><path d="M8 11V7a4 4 0 0 1 8 0v4"/>',
    }[name] || "";
    return `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">${p}</svg>`;
  };
  const b64ToBytes = (b64) => { const s = atob(b64 || ""); const a = new Uint8Array(s.length); for (let i = 0; i < s.length; i++) a[i] = s.charCodeAt(i); return a; };

  // ------------------------------------------------------------------ theme
  let hostTheme = window.matchMedia("(prefers-color-scheme: dark)").matches ? "dark" : "light";
  const applyTheme = () => {
    const pref = store.get("theme", "auto");
    document.documentElement.dataset.theme = pref === "auto" ? hostTheme : pref;
  };
  const themeButton = () => {
    const pref = store.get("theme", "auto");
    const b = h("button", { title: `Theme: ${pref} (click to change)`, html: icon(pref === "auto" ? "auto" : pref === "dark" ? "moon" : "sun") });
    b.onclick = () => {
      const next = { auto: "light", light: "dark", dark: "auto" }[store.get("theme", "auto")];
      store.set("theme", next); applyTheme();
      b.replaceWith(themeButton());
    };
    return b;
  };

  // ------------------------------------------------------------------ header
  const BADGE = {
    code: "#6a5cff", text: "#7a8592", markdown: "#2f6fde", html: "#e5662f", svg: "#e99a10", json: "#c58f00",
    csv: "#1f9d55", image: "#109c9c", video: "#e0447c", audio: "#a855f7", pdf: "#e5483b", font: "#526070",
    archive: "#b7791f", folder: "#d99a2b", pe: "#3b6fd8", binary: "#6b7280", error: "#e5483b",
  };
  function header(m, meta, toolEls = []) {
    bar.hidden = false;
    const badge = $("#badge");
    badge.textContent = m.kind === "folder" ? "DIR" : (m.ext || m.kind || "file").slice(0, 5);
    badge.style.setProperty("--badge", BADGE[m.kind] || BADGE.binary);
    $("#name").textContent = m.name || "";
    $("#name").title = m.path || "";
    const metaEl = $("#meta"); metaEl.textContent = "";
    for (const x of [fmtSize(m.size), ...meta, fmtDate(m.mtime)]) if (x) metaEl.append(h("span", {}, x));
    tools.textContent = "";
    tools.append(...toolEls, themeButton());
    $("#back")?.remove();
    if (back) {
      bar.prepend(h("button", { id: "back", title: "Back to folder (Alt+←, Backspace)", html: icon("left"), onclick: goBack }));
      tools.prepend(h("button", { title: "Open in default app", html: icon("external"), onclick: () => window.chrome?.webview?.postMessage("openfile") }));
    }
  }
  const addMeta = (txt) => { if (txt) $("#meta").insertBefore(h("span", {}, txt), $("#meta").lastChild); };
  function seg(options, value, onChange) {
    const el = h("div", { class: "seg" });
    for (const [val, label] of options) {
      const b = h("button", { class: val === value ? "on" : null }, label);
      b.onclick = () => { for (const x of el.children) x.classList.toggle("on", x === b); onChange(val); };
      el.append(b);
    }
    return el;
  }
  const toggle = (iconName, title, on, onChange) => {
    const b = h("button", { title, class: on ? "on" : null, html: icon(iconName) });
    b.onclick = () => { on = !on; b.classList.toggle("on", on); onChange(on); };
    return b;
  };

  // ------------------------------------------------------------------ code
  function splitHighlighted(html) {
    // Split highlight.js output into lines, re-opening spans that cross line breaks.
    const out = []; const stack = []; let line = ""; let last = 0;
    const re = /<span[^>]*>|<\/span>|\n/g; let m;
    while ((m = re.exec(html))) {
      line += html.slice(last, m.index); last = re.lastIndex;
      const t = m[0];
      if (t === "\n") { out.push(line + "</span>".repeat(stack.length)); line = stack.join(""); }
      else if (t === "</span>") { stack.pop(); line += t; }
      else { stack.push(t); line += t; }
    }
    out.push(line + html.slice(last));
    return out;
  }
  function highlightLog(text) {
    return esc(text).replace(/^.*$/gm, (l) => {
      const ts = l.replace(/^(\[?\d{2,4}[-/.]\d{1,2}[-/.]\d{1,4}[T ]?[\d:.,]*Z?\]?|\[?\d{1,2}:\d{2}:\d{2}[.,\d]*\]?)/, '<span class="lg-ts">$1</span>');
      if (/\b(ERROR|ERR|FATAL|CRITICAL|EXCEPTION|FAIL(ED)?)\b/.test(l)) return `<span class="lg-err">${ts}</span>`;
      if (/\b(WARN(ING)?)\b/.test(l)) return `<span class="lg-warn">${ts}</span>`;
      if (/\b(DEBUG|TRACE|VERBOSE)\b/.test(l)) return `<span class="lg-dbg">${ts}</span>`;
      if (/\bINFO\b/.test(l)) return ts.replace(/\bINFO\b/, '<span class="lg-info">INFO</span>');
      return ts;
    });
  }
  function highlight(text, lang) {
    if (lang === "log") return highlightLog(text);
    if (lang && lang !== "plaintext" && text.length < 600000 && window.hljs && hljs.getLanguage(lang)) {
      try { return hljs.highlight(text, { language: lang, ignoreIllegals: true }).value; } catch {}
    }
    return esc(text);
  }
  function codeView(text, lang, m) {
    text = text.replace(/\r\n?/g, "\n");
    if (text.endsWith("\n")) text = text.slice(0, -1);
    const lines = splitHighlighted(highlight(text, lang));
    const wrap = store.get("wrap", false);
    const code = h("div", { class: "code" + (wrap ? " wrap" : "") });
    code.style.setProperty("--gw", String(lines.length).length + "ch");
    const CH = 800;
    for (let i = 0; i < lines.length; i += CH) {
      let s = "";
      const end = Math.min(lines.length, i + CH);
      for (let j = i; j < end; j++) s += `<div class="ln"><i>${j + 1}</i><b>${lines[j] || " "}</b></div>`;
      const c = h("div", { class: "chunk", html: s });
      if (end - i < CH) c.style.containIntrinsicSize = `auto ${(end - i) * 20}px`;
      code.append(c);
    }
    const sc = h("div", { class: "scroll" }, code);
    if (m && m.truncated) sc.append(h("div", { class: "truncated" }, `Showing the first ${fmtSize(m.text.length)} of ${fmtSize(m.size)}`));
    sc._lines = lines.length;
    sc._wrapToggle = () => toggle("wrap", "Word wrap", wrap, (on) => { store.set("wrap", on); code.classList.toggle("wrap", on); });
    return sc;
  }
  const textMeta = (m, lines) => [fmtNum(lines) + (lines === 1 ? " line" : " lines"), m.encoding, m.eol, langName(m.lang)];
  const LANG_NAMES = { cpp: "C++", csharp: "C#", javascript: "JavaScript", typescript: "TypeScript", python: "Python", xml: "XML", json: "JSON",
    yaml: "YAML", ini: "INI / TOML", bash: "Shell", powershell: "PowerShell", dos: "Batch", sql: "SQL", css: "CSS", scss: "SCSS",
    markdown: "Markdown", go: "Go", rust: "Rust", java: "Java", kotlin: "Kotlin", php: "PHP", ruby: "Ruby", objectivec: "Objective-C",
    vbnet: "Visual Basic", x86asm: "Assembly", c: "C", fsharp: "F#", log: "Log" };
  const langName = (l) => (!l || l === "plaintext") ? "" : LANG_NAMES[l] || (l[0].toUpperCase() + l.slice(1));

  // ------------------------------------------------------------------ renderers
  const R = {};

  R.code = R.text = (m) => {
    const v = codeView(m.text, m.lang, m);
    header(m, textMeta(m, v._lines), [v._wrapToggle()]);
    return v;
  };

  R.json = (m) => {
    let formatted = null, info = "";
    if (m.text.length < 8e6 && !m.truncated) {
      try {
        const obj = JSON.parse(m.text);
        formatted = JSON.stringify(obj, null, 2);
        info = Array.isArray(obj) ? fmtNum(obj.length) + " items" : obj && typeof obj === "object" ? fmtNum(Object.keys(obj).length) + " keys" : "";
      } catch { info = ""; }
    }
    let mode = formatted && store.get("jsonMode", "pretty") === "pretty" ? "pretty" : "raw";
    const holder = h("div", { class: "scroll", style: { overflow: "hidden" } });
    let wrapBtn;
    const show = () => {
      const v = codeView(mode === "pretty" ? formatted : m.text, "json", m);
      holder.replaceChildren(v);
      return v;
    };
    const v = show();
    const segEl = formatted ? seg([["pretty", "Formatted"], ["raw", "Raw"]], mode, (x) => { mode = x; store.set("jsonMode", x); show(); }) : null;
    wrapBtn = v._wrapToggle();
    const rawLines = m.text.split("\n").length;
    header(m, [info, formatted && rawLines < 3 && m.text.length > 120 ? "minified" : fmtNum(rawLines) + " lines", m.encoding], [segEl, wrapBtn]);
    return holder;
  };

  function sanitize(root) {
    root.querySelectorAll("script,iframe,object,embed,style,link,meta,base,form,frame,frameset").forEach((e) => e.remove());
    root.querySelectorAll("*").forEach((e) => {
      for (const a of [...e.attributes]) {
        const n = a.name.toLowerCase();
        if (n.startsWith("on") || ((n === "href" || n === "src" || n === "xlink:href") && /^\s*(javascript|vbscript|data:text)/i.test(a.value))) e.removeAttribute(a.name);
      }
    });
    root.querySelectorAll("img[src],video[src],audio[src],source[src]").forEach((e) => {
      const s = e.getAttribute("src");
      if (!/^(https?:|data:)/i.test(s)) { try { e.src = new URL(s.replace(/\\/g, "/"), "https://file.preview/").href; } catch {} }
    });
    root.querySelectorAll("a[href]").forEach((a) => {
      const href = a.getAttribute("href");
      if (href.startsWith("#")) {
        a.addEventListener("click", (ev) => { ev.preventDefault(); const t = root.querySelector(`[id="${CSS.escape(decodeURIComponent(href.slice(1)))}"]`); if (t) t.scrollIntoView({ behavior: "smooth" }); });
      } else if (/^(https?|mailto):/i.test(href)) {
        a.addEventListener("click", (ev) => { ev.preventDefault(); window.chrome?.webview?.postMessage("open:" + a.href); });
        a.title = a.href;
      } else a.addEventListener("click", (ev) => ev.preventDefault());
    });
  }

  R.markdown = (m) => {
    let mode = store.get("mdMode", "rendered");
    const holder = h("div", { class: "scroll", style: { overflow: "hidden" } });
    let lines = m.text.split("\n").length;
    const render = () => {
      if (mode === "source") { holder.replaceChildren(codeView(m.text, "markdown", m)); return; }
      const art = h("article", { class: "md" });
      try {
        const slug = (s) => s.toLowerCase().trim().replace(/<[^>]+>/g, "").replace(/[^\p{L}\p{N}\s-]/gu, "").replace(/\s+/g, "-");
        art.innerHTML = marked.parse(m.text, { gfm: true, breaks: false });
        art.querySelectorAll("h1,h2,h3,h4,h5,h6").forEach((x) => { if (!x.id) x.id = slug(x.textContent); });
      } catch (e) { art.textContent = m.text; }
      sanitize(art);
      art.querySelectorAll("pre code").forEach((c) => {
        const lang = (c.className.match(/language-([\w+#-]+)/) || [])[1];
        const l = lang && hljs.getLanguage(lang) ? lang : null;
        try { c.innerHTML = l ? hljs.highlight(c.textContent, { language: l, ignoreIllegals: true }).value : esc(c.textContent); } catch {}
      });
      art.querySelectorAll("li > input[type=checkbox]").forEach((c) => (c.disabled = true));
      const sc = h("div", { class: "scroll" }, art);
      holder.replaceChildren(sc);
    };
    render();
    const words = (m.text.match(/[\p{L}\p{N}']+/gu) || []).length;
    header(m, [fmtNum(words) + " words", fmtNum(lines) + " lines", Math.max(1, Math.round(words / 230)) + " min read"],
      [seg([["rendered", "Preview"], ["source", "Source"]], mode, (x) => { mode = x; store.set("mdMode", x); render(); })]);
    return holder;
  };

  R.html = (m) => {
    let mode = store.get("htmlMode", "rendered");
    const holder = h("div", { class: "scroll", style: { overflow: "hidden" } });
    const render = () => {
      if (mode === "source") holder.replaceChildren(codeView(m.text, "xml", m));
      else holder.replaceChildren(h("iframe", { class: "full", sandbox: "", src: m.url, referrerpolicy: "no-referrer" }));
    };
    render();
    const title = (m.text.match(/<title[^>]*>([^<]*)<\/title>/i) || [])[1];
    header(m, [title && title.trim(), fmtNum(m.text.split("\n").length) + " lines"],
      [seg([["rendered", "Page"], ["source", "Source"]], mode, (x) => { mode = x; store.set("htmlMode", x); render(); })]);
    return holder;
  };

  R.svg = (m) => {
    let mode = store.get("svgMode", "image");
    const holder = h("div", { class: "scroll", style: { overflow: "hidden" } });
    const render = () => holder.replaceChildren(mode === "source" ? codeView(m.text, "xml", m) : imageStage(m.url, m, true));
    header(m, [], [seg([["image", "Image"], ["source", "Source"]], mode, (x) => { mode = x; store.set("svgMode", x); render(); })]);
    render();
    return holder;
  };

  // ---------- image viewer with zoom & pan
  function imageStage(src, m, isSvg) {
    const stage = h("div", { class: "stage" + (/^(jpe?g|jfif|jpe)$/.test(m.ext) ? "" : " checker") });
    const img = h("img", { draggable: "false", alt: "", decoding: "async" });
    const chip = h("div", { class: "chip", style: { opacity: 0 } });
    stage.append(img, chip);
    let w = 0, hgt = 0, nw = 0, nh = 0, scale = 1, x = 0, y = 0, fitMode = true, chipTimer;
    const fitScale = () => {
      const r = stage.getBoundingClientRect();
      const pad = 24;
      const f = Math.min((r.width - pad) / w, (r.height - pad) / hgt);
      if (Math.max(w, hgt) < 160) return Math.min(f, Math.max(1, Math.floor(256 / Math.max(w, hgt))));
      return Math.min(1, f);
    };
    const apply = () => {
      img.style.transform = `translate(${x}px,${y}px) scale(${scale})`;
      img.classList.toggle("pixel", scale > 2);
      chip.textContent = `${fmtNum(m.width || nw)} × ${fmtNum(m.height || nh)}  ·  ${Math.round(scale * 100 * w / (m.width || nw || w))}%`;
    };
    const flashChip = () => { chip.style.opacity = 1; clearTimeout(chipTimer); chipTimer = setTimeout(() => (chip.style.opacity = 0), 1600); };
    const fit = () => {
      if (!w) return;
      const r = stage.getBoundingClientRect();
      scale = fitScale(); fitMode = true;
      x = (r.width - w * scale) / 2; y = (r.height - hgt * scale) / 2; apply();
    };
    const zoomAt = (ns, cx, cy) => {
      ns = Math.min(64, Math.max(0.02, ns));
      x = cx - (cx - x) * (ns / scale); y = cy - (cy - y) * (ns / scale); scale = ns; fitMode = false; apply(); flashChip();
    };
    img.onload = () => {
      w = nw = img.naturalWidth; hgt = nh = img.naturalHeight;
      if (isSvg && (!w || !hgt)) { w = nw = 800; hgt = nh = 600; }
      if (isSvg && Math.max(w, hgt) < 400) { const k = 400 / Math.max(w, hgt); w *= k; hgt *= k; }
      img.style.width = w + "px"; img.style.height = hgt + "px";
      fit(); flashChip();
      if (!m.width) addMeta(`${fmtNum(img.naturalWidth)} × ${fmtNum(img.naturalHeight)}`);
    };
    img.onerror = () => stage.replaceWith(message("warn", "Can't display this image", "The image is damaged or uses an unsupported encoding."));
    img.src = src;
    stage.addEventListener("wheel", (e) => {
      e.preventDefault();
      const r = stage.getBoundingClientRect();
      zoomAt(scale * Math.pow(1.0018, -e.deltaY), e.clientX - r.left, e.clientY - r.top);
    }, { passive: false });
    let drag = null;
    stage.addEventListener("pointerdown", (e) => { if (e.button) return; drag = { sx: e.clientX - x, sy: e.clientY - y }; stage.setPointerCapture(e.pointerId); stage.classList.add("dragging"); });
    stage.addEventListener("pointermove", (e) => { if (!drag) return; x = e.clientX - drag.sx; y = e.clientY - drag.sy; fitMode = false; apply(); });
    const end = () => { drag = null; stage.classList.remove("dragging"); };
    stage.addEventListener("pointerup", end); stage.addEventListener("pointercancel", end);
    stage.addEventListener("dblclick", (e) => {
      const r = stage.getBoundingClientRect();
      if (fitMode || Math.abs(scale - fitScale()) < 0.001) zoomAt((m.width || nw) / w, e.clientX - r.left, e.clientY - r.top); else { fit(); flashChip(); }
    });
    const ro = new ResizeObserver(() => { if (fitMode) fit(); });
    ro.observe(stage);
    cleanup.push(() => ro.disconnect());
    stage._fit = () => { fit(); flashChip(); };
    stage._actual = () => { const r = stage.getBoundingClientRect(); zoomAt((m.width || nw) / w, r.width / 2, r.height / 2); };
    return stage;
  }

  R.image = (m) => {
    const stage = imageStage(m.src || m.url, m, false);
    const meta = [m.width ? `${fmtNum(m.width)} × ${fmtNum(m.height)}` : "", (m.format || "").replace(/\s*(Decoder|Codec)$/i, ""), m.thumbnailOnly ? "thumbnail" : ""];
    header(m, meta, [
      h("button", { title: "Fit to window (double-click)", html: icon("fit"), onclick: () => stage._fit() }),
      h("button", { title: "Actual size" }, "1:1"),
    ]);
    tools.children[1].onclick = () => stage._actual();
    return stage;
  };

  // ---------- video player with full controls
  R.video = (m) => {
    const wrap = h("div", { class: "video", tabindex: "0" });
    const v = h("video", { src: m.url, autoplay: store.get("autoplay", true), playsinline: true, preload: "auto", poster: m.poster || null });
    v.loop = store.get("loop", true);
    v.muted = store.get("muted", true);
    v.volume = store.get("volume", 1);
    v.playbackRate = 1;

    const btn = (ic, title, cls = "") => h("button", { class: "vb " + cls, title, html: icon(ic) });
    const playBtn = btn("play", "Play / pause (Space, K)");
    const backBtn = btn("back10", "Back 10 s (J, ←5 s)");
    const fwdBtn = btn("fwd10", "Forward 10 s (L, →5 s)");
    const muteBtn = btn("vol", "Mute (M)");
    const vol = h("input", { type: "range", class: "vol", min: 0, max: 100, value: Math.round(v.volume * 100), title: "Volume (↑ ↓)" });
    const time = h("span", { class: "vtime" }, "0:00 / 0:00");
    const speedBtn = h("button", { class: "vb speed", title: "Playback speed (< >)" }, "1×");
    const loopBtn = btn("loop", "Loop", v.loop ? "on" : "");
    const openBtn = btn("external", "Open in default player");
    const seek = h("div", { class: "seek" }, h("div", { class: "buf" }), h("div", { class: "fill" }), h("div", { class: "knob" }), h("div", { class: "tip" }, "0:00"));
    const bar = h("div", { class: "vbar" }, seek,
      h("div", { class: "vrow" }, playBtn, backBtn, fwdBtn, h("div", { class: "volwrap" }, muteBtn, vol), time,
        h("div", { style: { flex: 1 } }), speedBtn, loopBtn, openBtn));
    const flash = h("div", { class: "vflash" });
    wrap.append(v, flash, bar);

    const SPEEDS = [0.25, 0.5, 0.75, 1, 1.25, 1.5, 1.75, 2];
    const showFlash = (ic, text) => {
      flash.innerHTML = ic ? icon(ic) : `<span>${esc(text)}</span>`;
      flash.classList.remove("show"); void flash.offsetWidth; flash.classList.add("show");
    };
    const togglePlay = () => { if (v.paused || v.ended) v.play().catch(() => {}); else v.pause(); };
    const skip = (s) => { if (!isFinite(v.duration)) return; v.currentTime = Math.max(0, Math.min(v.duration, v.currentTime + s)); showFlash(null, (s > 0 ? "+" : "−") + Math.abs(s) + " s"); poke(); };
    const setVol = (x) => { v.volume = Math.max(0, Math.min(1, x)); if (v.volume > 0) v.muted = false; showFlash(null, Math.round(v.volume * 100) + "%"); poke(); };
    const setSpeed = (dir) => {
      const i = SPEEDS.indexOf(v.playbackRate);
      v.playbackRate = SPEEDS[Math.max(0, Math.min(SPEEDS.length - 1, (i < 0 ? 3 : i) + dir))];
      showFlash(null, v.playbackRate + "×"); poke();
    };
    const updVol = () => {
      const level = v.muted || v.volume === 0 ? 0 : v.volume;
      muteBtn.innerHTML = icon(level === 0 ? "mute" : level < 0.5 ? "vollow" : "vol");
      vol.value = Math.round(level * 100);
      vol.style.setProperty("--p", level * 100 + "%");
    };
    const updTime = () => {
      const d = v.duration || 0;
      time.textContent = `${fmtTime(v.currentTime)} / ${fmtTime(d)}`;
      const p = d ? (v.currentTime / d) * 100 : 0;
      seek.style.setProperty("--p", p + "%");
      if (d && v.buffered.length) seek.style.setProperty("--b", (v.buffered.end(v.buffered.length - 1) / d) * 100 + "%");
    };

    // auto-hide controls while playing
    let idle;
    const poke = () => {
      wrap.classList.remove("idle");
      clearTimeout(idle);
      idle = setTimeout(() => { if (!v.paused && !seek._drag) wrap.classList.add("idle"); }, 2200);
    };
    wrap.addEventListener("mousemove", poke);
    wrap.addEventListener("mouseleave", () => { if (!v.paused) wrap.classList.add("idle"); });

    v.addEventListener("click", () => { wrap.focus(); togglePlay(); });
    playBtn.onclick = togglePlay;
    backBtn.onclick = () => skip(-10);
    fwdBtn.onclick = () => skip(10);
    muteBtn.onclick = () => { v.muted = !v.muted; if (!v.muted && v.volume === 0) v.volume = 0.5; };
    vol.oninput = () => { v.volume = vol.value / 100; v.muted = v.volume === 0; };
    speedBtn.onclick = () => setSpeed(v.playbackRate >= 2 ? -(SPEEDS.length) : 1);
    loopBtn.onclick = () => { v.loop = !v.loop; store.set("loop", v.loop); loopBtn.classList.toggle("on", v.loop); };
    openBtn.onclick = () => { v.pause(); window.chrome?.webview?.postMessage("openfile"); };

    // seeking by click / drag, with hover time tip
    const seekTo = (e) => {
      const r = seek.getBoundingClientRect();
      const p = Math.max(0, Math.min(1, (e.clientX - r.left) / r.width));
      if (isFinite(v.duration)) v.currentTime = p * v.duration;
      updTime();
    };
    seek.addEventListener("pointerdown", (e) => { seek._drag = true; seek.setPointerCapture(e.pointerId); seekTo(e); });
    seek.addEventListener("pointermove", (e) => {
      const r = seek.getBoundingClientRect();
      const p = Math.max(0, Math.min(1, (e.clientX - r.left) / r.width));
      const tip = seek.querySelector(".tip");
      tip.textContent = fmtTime(p * (v.duration || 0));
      tip.style.left = p * 100 + "%";
      if (seek._drag) seekTo(e);
    });
    seek.addEventListener("pointerup", () => { seek._drag = false; poke(); });

    v.addEventListener("play", () => { playBtn.innerHTML = icon("pause"); wrap.classList.remove("paused"); showFlash("play"); poke(); });
    v.addEventListener("pause", () => { playBtn.innerHTML = icon("play"); wrap.classList.add("paused", ); wrap.classList.remove("idle"); showFlash("pause"); });
    v.addEventListener("timeupdate", updTime);
    v.addEventListener("progress", updTime);
    v.addEventListener("ratechange", () => (speedBtn.textContent = v.playbackRate + "×"));
    v.addEventListener("volumechange", () => { store.set("muted", v.muted); store.set("volume", v.volume); updVol(); });
    v.addEventListener("loadedmetadata", () => { addMeta(`${v.videoWidth} × ${v.videoHeight}`); addMeta(fmtTime(v.duration)); updTime(); });
    v.addEventListener("error", () => {
      wrap.replaceWith(binaryCard(m, "This video uses a codec the built-in player doesn't support. Use “Open in default player”.", m.poster));
    });

    const key = (e) => {
      if (e.target.closest && e.target.closest("input:not(.vol),[contenteditable]")) return;
      const k = e.key;
      const handled = {
        " ": togglePlay, k: togglePlay, K: togglePlay,
        ArrowLeft: () => skip(-5), ArrowRight: () => skip(5), j: () => skip(-10), l: () => skip(10), J: () => skip(-10), L: () => skip(10),
        ArrowUp: () => setVol(v.volume + 0.05), ArrowDown: () => setVol(v.volume - 0.05),
        m: () => (v.muted = !v.muted), M: () => (v.muted = !v.muted),
        "<": () => setSpeed(-1), ">": () => setSpeed(1),
        ",": () => { if (v.paused) v.currentTime = Math.max(0, v.currentTime - 1 / 30); },
        ".": () => { if (v.paused) v.currentTime = Math.min(v.duration || 0, v.currentTime + 1 / 30); },
        Home: () => (v.currentTime = 0), End: () => (v.currentTime = Math.max(0, (v.duration || 0) - 0.1)),
      }[k] || (/^[0-9]$/.test(k) && isFinite(v.duration) ? () => (v.currentTime = (v.duration * +k) / 10) : null);
      if (handled) { e.preventDefault(); handled(); poke(); }
    };
    document.addEventListener("keydown", key);
    cleanup.push(() => { clearTimeout(idle); document.removeEventListener("keydown", key); v.pause(); v.removeAttribute("src"); v.load(); });
    updVol();
    if (!v.autoplay) wrap.classList.add("paused");
    header(m, []);
    return wrap;
  };

  R.audio = (m) => {
    const a = h("audio", { src: m.url, preload: "metadata" });
    a.volume = store.get("volume", 1);
    const art = h("div", { class: "art" });
    if (m.art) art.append(h("img", { src: m.art, alt: "" })); else art.innerHTML = icon("music");
    const playBtn = h("button", { class: "play", title: "Play (Space)", html: icon("play") });
    const range = h("input", { type: "range", min: 0, max: 1000, value: 0 });
    const cur = h("span", {}, "0:00"), dur = h("span", {}, "0:00");
    const sub = [m.artist, m.album, m.year].filter(Boolean).join(" · ");
    const card = h("div", { class: "audio-card" }, art,
      h("div", { class: "a-title" }, m.title || m.name.replace(/\.[^.]+$/, "")),
      h("div", { class: "a-sub" }, sub || " "),
      h("div", { class: "player" }, playBtn, h("div", { class: "track" }, range, h("div", { class: "times" }, cur, dur))));
    const toggle = () => (a.paused ? a.play() : a.pause());
    playBtn.onclick = toggle;
    a.onplay = () => (playBtn.innerHTML = icon("pause"));
    a.onpause = () => (playBtn.innerHTML = icon("play"));
    a.onloadedmetadata = () => { dur.textContent = fmtTime(a.duration); addMeta(fmtTime(a.duration)); };
    a.ontimeupdate = () => {
      if (!a.duration) return;
      const p = a.currentTime / a.duration;
      if (!range._drag) range.value = p * 1000;
      range.style.setProperty("--p", p * 100 + "%");
      cur.textContent = fmtTime(a.currentTime);
    };
    a.onerror = () => { playBtn.disabled = true; card.append(h("div", { class: "note", style: { marginTop: "16px" } }, "This audio format can't be played here.")); };
    range.oninput = () => { range._drag = true; range.style.setProperty("--p", range.value / 10 + "%"); };
    range.onchange = () => { range._drag = false; if (a.duration) a.currentTime = (range.value / 1000) * a.duration; };
    const key = (e) => { if (e.code === "Space") { e.preventDefault(); toggle(); } };
    document.addEventListener("keydown", key);
    cleanup.push(() => { document.removeEventListener("keydown", key); a.pause(); a.removeAttribute("src"); a.load(); });
    header(m, [m.genre !== "Other" && m.genre, m.bitrate && Math.round(m.bitrate / 1000) + " kbps"]);
    return h("div", { class: "audio" }, card, a);
  };

  R.pdf = (m) => {
    header(m, []);
    return h("iframe", { class: "full", src: m.url + "#view=FitH" });
  };

  R.font = (m) => {
    const fam = "pv" + Date.now();
    const box = h("div", { class: "font", style: { fontFamily: `${fam}, var(--sans)` } });
    const ff = new FontFace(fam, `url("${m.url}")`);
    ff.load().then((f) => { document.fonts.add(f); cleanup.push(() => document.fonts.delete(f)); })
      .catch(() => box.replaceWith(message("warn", "Can't load this font", "The font file is damaged or unsupported.")));
    const sample = "The quick brown fox jumps over the lazy dog";
    box.append(h("div", { class: "big sample", contenteditable: "plaintext-only", spellcheck: "false" }, m.title || m.name.replace(/\.[^.]+$/, "")));
    for (const s of [12, 16, 20, 28, 36, 48]) box.append(h("div", { class: "row" }, h("i", {}, s), h("div", { class: "sample", style: { fontSize: s + "px" }, contenteditable: "plaintext-only", spellcheck: "false" }, sample)));
    const g = h("div", { class: "glyphs" });
    for (const c of "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789&@?!%$€#*(){}[]") g.append(h("div", {}, c));
    box.append(g);
    header(m, [m.title, "Click any sample to type"]);
    return h("div", { class: "scroll" }, box);
  };

  // ---------- archives
  R.archive = (m) => {
    const root = { name: "", dirs: new Map(), files: [], size: 0, count: 0 };
    let files = 0, total = 0, packed = 0, encrypted = false;
    for (const [name, size, csize, date, enc] of m.entries) {
      const isDir = name.endsWith("/");
      const parts = name.split("/").filter(Boolean);
      let node = root;
      const upto = isDir ? parts.length : parts.length - 1;
      for (let i = 0; i < upto; i++) {
        let d = node.dirs.get(parts[i]);
        if (!d) { d = { name: parts[i], dirs: new Map(), files: [], size: 0, count: 0, date: "" }; node.dirs.set(parts[i], d); }
        if (!isDir) { d.size += size; d.count++; }
        if (isDir && i === upto - 1) d.date = date;
        node = d;
      }
      if (!isDir && parts.length) { node.files.push({ name: parts[parts.length - 1], size, date }); files++; total += size; packed += csize; if (enc) encrypted = true; }
    }
    const list = h("div", { class: "tree" });
    const rowFor = (item, depth, isDir) => {
      const r = h("div", { class: "row " + (isDir ? "dir closed" : "file"), style: { "--d": depth } });
      r.innerHTML = (isDir ? icon("chev").replace("<svg", '<svg class="tw"') : '<span style="width:12px;flex:none"></span>') +
        icon(isDir ? "folder" : "file").replace("<svg", '<svg class="ic"');
      r.append(h("span", { class: "nm", title: item.name }, item.name),
        h("span", { class: "sz" }, isDir ? fmtNum(item.count) + " files" : fmtSize(item.size)),
        h("span", { class: "dt" }, item.date || ""));
      return r;
    };
    const renderInto = (node, depth, after) => {
      const rows = [];
      const dirs = [...node.dirs.values()].sort((a, b) => a.name.localeCompare(b.name, undefined, { numeric: true }));
      const fls = node.files.slice().sort((a, b) => a.name.localeCompare(b.name, undefined, { numeric: true }));
      for (const d of dirs) {
        const r = rowFor(d, depth, true);
        let kids = null;
        r.onclick = () => {
          if (kids) { kids.forEach((k) => k._remove()); kids = null; r.classList.add("closed"); }
          else { kids = renderInto(d, depth + 1, r); r.classList.remove("closed"); }
        };
        r._remove = () => { if (kids) kids.forEach((k) => k._remove()); r.remove(); };
        rows.push(r);
      }
      for (const f of fls) { const r = rowFor(f, depth, false); r._remove = () => r.remove(); rows.push(r); }
      if (after) after.after(...rows); else list.append(...rows);
      return rows;
    };
    const top = renderInto(root, 0, null);
    if (root.dirs.size === 1 && !root.files.length) top[0].click();   // single top folder: open it
    const ratio = total ? Math.round((1 - packed / total) * 100) : 0;
    const box = h("div", { class: "info" });
    box.append(h("div", { class: "hero" }, m.icon ? h("img", { src: m.icon, alt: "" }) : null,
      h("div", {}, h("div", { class: "t" }, m.name),
        h("div", { class: "s" }, `${fmtNum(files)} files · ${fmtSize(total)} uncompressed` + (ratio > 0 ? ` · ${ratio}% saved` : ""),
          encrypted ? h("span", { class: "pill", style: { marginLeft: "8px" } }, "Encrypted") : null))));
    if (m.note) box.append(h("div", { class: "note" }, m.note));
    box.append(list);
    header(m, [fmtNum(files) + " files", fmtSize(total) + " unpacked"]);
    return h("div", { class: "scroll" }, box);
  };

  // ---------- executables & binaries
  function hexDump(bytes, totalSize) {
    const rows = [];
    const hx = (b) => (b < 16 ? "0" : "") + b.toString(16).toUpperCase();
    for (let off = 0; off < bytes.length; off += 16) {
      let hexs = "", asc = "";
      for (let i = 0; i < 16; i++) {
        if (off + i < bytes.length) {
          const b = bytes[off + i];
          hexs += (b === 0 ? `<span class="z">00</span>` : hx(b)) + (i === 7 ? "  " : " ");
          asc += b >= 32 && b < 127 ? esc(String.fromCharCode(b)) : '<span class="z">·</span>';
        } else hexs += "   " + (i === 7 ? " " : "");
      }
      rows.push(`<div><span class="o">${off.toString(16).toUpperCase().padStart(8, "0")}</span>  ${hexs} <span class="p">${asc}</span></div>`);
    }
    const box = h("div", { class: "hex" });
    for (let i = 0; i < rows.length; i += 512) box.append(h("div", { class: "chunk", style: { padding: 0 }, html: rows.slice(i, i + 512).join("") }));
    const wrap = h("div", {}, h("h3", { class: "sec" }, totalSize > bytes.length ? `Hex · first ${fmtSize(bytes.length)}` : "Hex"), box);
    return wrap;
  }
  function binaryCard(m, note, thumb) {
    const box = h("div", { class: "info" });
    box.append(h("div", { class: "hero" }, m.icon ? h("img", { src: m.icon, alt: "" }) : null,
      h("div", {}, h("div", { class: "t" }, m.name), h("div", { class: "s" }, [fmtSize(m.size), fmtDate(m.mtime)].filter(Boolean).join(" · ")))));
    if (thumb) box.append(h("img", { class: "thumb", src: thumb, alt: "" }));
    if (note) box.append(h("div", { class: "note" }, note));
    if (m.hex) box.append(hexDump(b64ToBytes(m.hex), m.size));
    return h("div", { class: "scroll" }, box);
  }
  R.binary = (m) => { header(m, []); return binaryCard(m, m.note, m.thumb); };

  R.pe = (m) => {
    const p = m.pe || {};
    const box = h("div", { class: "info" });
    box.append(h("div", { class: "hero" }, m.icon ? h("img", { src: m.icon, alt: "" }) : null,
      h("div", {}, h("div", { class: "t" }, p.FileDescription || p.ProductName || m.name),
        h("div", { class: "s" }, [p.CompanyName, p.FileVersion && "v" + p.FileVersion].filter(Boolean).join(" · ") || m.name),
        h("div", { style: { marginTop: "6px" } },
          p.Machine ? h("span", { class: "pill" }, p.Machine) : null,
          p.Type ? h("span", { class: "pill" }, p.Type) : null,
          p.dotnet ? h("span", { class: "pill" }, ".NET") : null,
          p.signed ? h("span", { class: "pill" }, "Signed") : null))));
    const kv = h("dl", { class: "kv" });
    const rows = [["Product", p.ProductName], ["Product version", p.ProductVersion], ["File version", p.FileVersion], ["Company", p.CompanyName],
      ["Copyright", p.LegalCopyright], ["Original name", p.OriginalFilename], ["Subsystem", p.Subsystem], ["Linked", p.Linked], ["Size", fmtSize(m.size)]];
    for (const [k, v] of rows) if (v) kv.append(h("dt", {}, k), h("dd", {}, v));
    box.append(kv);
    if (m.hex) box.append(hexDump(b64ToBytes(m.hex), m.size));
    header(m, [p.Machine, p.FileVersion && "v" + p.FileVersion]);
    return h("div", { class: "scroll" }, box);
  };

  // ---------- csv
  function parseCsv(text, delim, maxRows) {
    const rows = []; let row = [], f = "", q = false, i = 0; const n = text.length;
    while (i < n && rows.length < maxRows) {
      const c = text[i];
      if (q) {
        if (c === '"') { if (text[i + 1] === '"') { f += '"'; i += 2; continue; } q = false; i++; continue; }
        f += c; i++; continue;
      }
      if (c === '"' && f === "") { q = true; i++; continue; }
      if (c === delim) { row.push(f); f = ""; i++; continue; }
      if (c === "\n" || c === "\r") { row.push(f); rows.push(row); row = []; f = ""; i += c === "\r" && text[i + 1] === "\n" ? 2 : 1; continue; }
      f += c; i++;
    }
    if ((f !== "" || row.length) && rows.length < maxRows) { row.push(f); rows.push(row); }
    return { rows, more: i < n };
  }
  R.csv = (m) => {
    let delim = m.lang === "tsv" ? "\t" : ",";
    if (m.lang !== "tsv") {
      const first = m.text.slice(0, 4000).split("\n")[0];
      const counts = [",", ";", "\t", "|"].map((d) => [d, first.split(d).length]);
      counts.sort((a, b) => b[1] - a[1]); if (counts[0][1] > 1) delim = counts[0][0];
    }
    const MAX = 5000;
    const { rows, more } = parseCsv(m.text, delim, MAX + 1);
    const head = rows.shift() || [];
    const cols = Math.max(head.length, ...rows.slice(0, 200).map((r) => r.length));
    const numeric = [];
    for (let c = 0; c < cols; c++) {
      let num = 0, tot = 0;
      for (const r of rows.slice(0, 200)) { const v = (r[c] || "").trim(); if (!v) continue; tot++; if (/^[-+]?[\d\s.,]*\d(e[-+]?\d+)?%?$/i.test(v)) num++; }
      numeric[c] = tot && num / tot > 0.8;
    }
    let html = "<thead><tr><th class=rn></th>";
    for (let c = 0; c < cols; c++) html += `<th title="${esc(head[c] || "")}">${esc(head[c] || "")}</th>`;
    html += "</tr></thead><tbody>";
    rows.forEach((r, i) => {
      html += `<tr><td class=rn>${i + 1}</td>`;
      for (let c = 0; c < cols; c++) { const v = r[c] ?? ""; html += `<td${numeric[c] ? " class=num" : ""} title="${v.length > 40 ? esc(v) : ""}">${esc(v)}</td>`; }
      html += "</tr>";
    });
    html += "</tbody>";
    const table = h("table", { class: "grid", html });
    const sc = h("div", { class: "scroll" }, table);
    if (more || m.truncated) sc.append(h("div", { class: "truncated" }, `Showing the first ${fmtNum(rows.length)} rows`));
    const dn = { ",": "comma", ";": "semicolon", "\t": "tab", "|": "pipe" }[delim];
    header(m, [fmtNum(rows.length) + (more ? "+" : "") + " rows", cols + " columns", dn + "-separated", m.encoding]);
    return sc;
  };

  // ---------- misc
  function message(ic, title, text) {
    return h("div", { class: "center" }, h("div", { class: "msg", html: icon(ic) }, h("div", { class: "t" }, title), h("div", {}, text)));
  }
  R.error = (m) => { header(m, []); return message("warn", "Can't preview this file", m.error || "Something went wrong."); };

  // ------------------------------------------------------------------ dispatch
  function teardown() {
    for (const f of cleanup.splice(0)) { try { f(); } catch {} }
    view.querySelectorAll("video,audio").forEach((v) => { try { v.pause(); } catch {} });
  }
  function show(m) {
    if (m.nested) {   // the reply to EP.preview(); drop it if the host moved on meanwhile
      if (!nestPending || m.nested !== nestPending.id) return;
      back = nestPending.back;
    } else back = null;
    nestPending = null;
    teardown();
    current = m;
    if (m.theme) { hostTheme = m.theme; applyTheme(); }
    let el;
    try { el = (R[m.kind] || R.binary)(m); }
    catch (e) { console.error(e); el = R.error({ ...m, kind: "error", error: String(e && e.message || e) }); }
    view.replaceChildren(el);
    if (m.nested) {   // the second click of a double-click must not land on the new preview
      view.style.pointerEvents = "none";
      const t = setTimeout(() => (view.style.pointerEvents = ""), 400);
      cleanup.push(() => { clearTimeout(t); view.style.pointerEvents = ""; });
    }
  }
  function goBack() {
    if (!back) return;
    const m = back();
    show(m);
  }
  function clear() {
    teardown();
    current = null; back = null; nestPending = null;
    $("#back")?.remove();
    view.replaceChildren();
    bar.hidden = true;
  }
  function onMessage(m) {
    if (!m || typeof m !== "object") return;
    if (m.type === "show") show(m);
    else if (m.type === "clear") clear();
    else if (router) router(m);
  }

  let router = null;
  window.EP = {
    R, h, esc, icon, fmtSize, fmtNum, store, header, $,
    send: (...parts) => window.chrome?.webview?.postMessage(parts.join("\t")),
    onCleanup: (f) => cleanup.push(f),
    setRouter: (f) => (router = f),
    // Preview `path` in place of the current folder view; `backFn` returns the message that restores it.
    preview: (path, backFn) => {
      nestPending = { id: ++nestSeq, back: backFn };
      window.chrome?.webview?.postMessage(["preview", nestSeq, path].join("\t"));
    },
  };
  document.addEventListener("keydown", (e) => {
    if (!back) return;
    const typing = e.target.closest && e.target.closest("input,textarea,[contenteditable]");
    if ((e.altKey && e.key === "ArrowLeft") || (!typing && (e.key === "Backspace" || e.key === "Escape"))) { e.preventDefault(); goBack(); }
  });
  document.addEventListener("mouseup", (e) => { if (back && e.button === 3) { e.preventDefault(); goBack(); } });

  applyTheme();
  if (window.chrome && chrome.webview) {
    chrome.webview.addEventListener("message", (e) => onMessage(e.data));
    window.addEventListener("load", () => chrome.webview.postMessage("ready"));
  } else {
    window.preview = onMessage;   // dev harness hook
  }
  document.addEventListener("contextmenu", (e) => { if (!e.target.closest(".code,.md,.grid,.hex,.kv,input,[contenteditable]")) e.preventDefault(); });
})();
