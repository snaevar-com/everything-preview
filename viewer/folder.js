/* Folder previews: an Everything-style browser.
 * Loaded after app.js; registers itself through window.EP (see app.js). */
(() => {
  "use strict";
  const { R, h, esc, icon, fmtSize, fmtNum, store, header, send, onCleanup, $, setRouter, preview } = window.EP;
  let view = null;   // receives "listing" / "results" / "sizes" messages
  setRouter((m) => (view && view[m.type] ? (view[m.type](m), true) : false));

  R.folder = (m) => {
    const ROW = 24;
    const rs = m.restore;   // set when coming back from a file that was previewed from this folder
    const st = {
      root: m.path, path: m.path, history: rs ? rs.history : [], items: [], listItems: [], icons: {}, rows: [], sel: -1,
      sort: store.get("folderSort", { key: "name", dir: 1 }), query: "", searching: false, mode: "list", searchId: 0, total: 0,
    };
    const el = h("div", { class: "fv" });
    const backBtn = h("button", { title: "Back (Alt+←)", html: icon("left") });
    const upBtn = h("button", { title: "Up one level (Backspace)", html: icon("up") });
    const crumbs = h("div", { class: "crumbs" });
    const input = h("input", { class: "fsearch", type: "search", spellcheck: "false",
      placeholder: m.everything ? "Search this folder and subfolders" : "Filter this folder" });
    const searchBox = h("label", { class: "fsearchbox", html: icon("search") }, input);
    const head = h("div", { class: "fhead" });
    const body = h("div", { class: "fbody", tabindex: "0" });
    const spacer = h("div", { class: "fspacer" });
    const rowsEl = h("div", { class: "frows" });
    body.append(spacer, rowsEl);
    const status = h("div", { class: "fstatus" });
    el.append(h("div", { class: "ftool" }, backBtn, upBtn, crumbs, searchBox), head, body, status);

    const cols = () => st.mode === "search"
      ? [["name", "Name"], ["dir", "Path"], ["size", "Size"], ["mtime", "Date modified"]]
      : [["name", "Name"], ["size", "Size"], ["mtime", "Date modified"]];
    const renderHead = () => {
      head.className = "fhead " + st.mode;
      body.className = "fbody " + st.mode;
      head.replaceChildren(...cols().map(([k, label]) => {
        const c = h("div", { class: "fc c-" + k + (st.sort.key === k ? " sorted" : "") }, label,
          st.sort.key === k ? h("span", { class: "arrow" }, st.sort.dir > 0 ? "▲" : "▼") : null);
        c.onclick = () => {
          st.sort = { key: k, dir: st.sort.key === k ? -st.sort.dir : (k === "name" || k === "dir" ? 1 : -1) };
          store.set("folderSort", st.sort); apply();
        };
        return c;
      }));
    };
    const fmtD = (ms) => ms ? new Date(ms).toLocaleString(undefined, { year: "numeric", month: "2-digit", day: "2-digit", hour: "2-digit", minute: "2-digit" }) : "";
    const iconFor = (it) => {
      if (it.isDir) return st.icons["/"];
      const i = it.name.lastIndexOf(".");
      return st.icons[i > 0 ? it.name.slice(i).toLowerCase() : ""];
    };
    const coll = new Intl.Collator(undefined, { numeric: true, sensitivity: "base" });

    const apply = () => {
      const q = st.mode === "list" ? st.query.toLowerCase() : "";
      const rows = q ? st.items.filter((it) => it.name.toLowerCase().includes(q)) : st.items.slice();
      const { key, dir } = st.sort;
      rows.sort((a, b) => {
        if (a.isDir !== b.isDir && key !== "dir") return a.isDir ? -1 : 1;   // folders first, like Everything
        let r = key === "name" ? coll.compare(a.name, b.name)
          : key === "dir" ? coll.compare(a.dir, b.dir) || coll.compare(a.name, b.name)
          : key === "size" ? a.size - b.size : a.mtime - b.mtime;
        if (!r) r = coll.compare(a.name, b.name);
        return r * dir;
      });
      st.rows = rows;
      st.sel = Math.min(st.sel, rows.length - 1);
      spacer.style.height = rows.length * ROW + "px";
      renderHead();
      paint(true);
      updateStatus();
    };
    const updateStatus = () => {
      if (st.denied) { status.textContent = "Access denied"; return; }
      if (st.mode === "search" || st.searching) {
        status.textContent = st.searching ? "Searching…"
          : `${fmtNum(st.total)} results` + (st.total > st.rows.length ? ` (showing ${fmtNum(st.rows.length)})` : "") + " · from the Everything index";
        return;
      }
      const dirs = st.rows.filter((r) => r.isDir).length, files = st.rows.length - dirs;
      const bytes = st.rows.reduce((t, r) => t + (r.size > 0 ? r.size : 0), 0);
      status.textContent = `${fmtNum(st.rows.length)} objects · ${fmtNum(dirs)} folders, ${fmtNum(files)} files · ${fmtSize(bytes)}`;
    };

    let lastPaint = "";
    const paint = (force) => {
      const top = body.scrollTop, hgt = body.clientHeight || 600;
      const first = Math.max(0, Math.floor(top / ROW) - 8), last = Math.min(st.rows.length, Math.ceil((top + hgt) / ROW) + 8);
      const sig = first + ":" + last + ":" + st.sel;
      if (!force && sig === lastPaint) return;
      lastPaint = sig;
      let html = "";
      for (let i = first; i < last; i++) {
        const it = st.rows[i], ic = iconFor(it);
        html += `<div class="fr${i === st.sel ? " sel" : ""}${it.hidden ? " hid" : ""}" data-i="${i}" style="top:${i * ROW}px">` +
          `<div class="fc c-name">${ic ? `<img src="${ic}" alt="">` : "<i></i>"}<span>${esc(it.name)}</span></div>` +
          (st.mode === "search" ? `<div class="fc c-dir" title="${esc(it.dir)}">${esc(it.dir)}</div>` : "") +
          `<div class="fc c-size">${it.size >= 0 ? fmtSize(it.size) : ""}</div><div class="fc c-mtime">${fmtD(it.mtime)}</div></div>`;
      }
      rowsEl.innerHTML = html;
    };
    body.addEventListener("scroll", () => paint(false), { passive: true });
    const ro = new ResizeObserver(() => paint(true));
    ro.observe(body);
    onCleanup(() => ro.disconnect());

    const join = (a, b) => (a.endsWith("\\") ? a : a + "\\") + b;
    const fullPath = (it) => join(st.mode === "search" && it.dir ? join(st.root, it.dir) : st.mode === "search" ? st.root : st.path, it.name);
    const select = (i, scroll = true) => {
      st.sel = Math.max(-1, Math.min(st.rows.length - 1, i));
      if (scroll && st.sel >= 0) {
        const y = st.sel * ROW;
        if (y < body.scrollTop) body.scrollTop = y;
        else if (y + ROW > body.scrollTop + body.clientHeight) body.scrollTop = y + ROW - body.clientHeight;
      }
      paint(true);
    };
    // Folders open in this browser; files are previewed in place, with Back returning here.
    const activate = (i, external) => {
      const it = st.rows[i]; if (!it) return;
      if (external) { send("openpath", fullPath(it)); return; }
      if (it.isDir) { navigate(fullPath(it), true); return; }
      const keep = { history: st.history.slice(), sel: it.name, top: body.scrollTop, query: st.query };
      const path = st.path, listing = st.listing;
      preview(fullPath(it), () => ({
        ...m, theme: null, path, name: path.replace(/\\$/, "").split("\\").pop() || path, listing, restore: keep,
      }));
    };
    // One click previews a file (Ctrl+click opens it instead). Selecting repaints the rows on
    // mousedown, so a "click" event never reaches a row: pair mousedown and mouseup by row index.
    let downRow = -1;
    rowsEl.addEventListener("mousedown", (e) => {
      const r = e.target.closest(".fr");
      downRow = r && !e.button ? +r.dataset.i : -1;
      if (r) { select(+r.dataset.i, false); body.focus(); }
    });
    rowsEl.addEventListener("mouseup", (e) => {
      const r = e.target.closest(".fr"), i = r ? +r.dataset.i : -1, it = st.rows[i];
      if (e.button || i < 0 || i !== downRow || !it) return;
      downRow = -1;
      if (!it.isDir || e.ctrlKey || e.detail >= 2) activate(i, e.ctrlKey);   // folders need a double-click
    });
    body.addEventListener("contextmenu", (e) => {
      e.preventDefault();
      const r = e.target.closest(".fr");
      if (r) { select(+r.dataset.i, false); send("ctxmenu", fullPath(st.rows[+r.dataset.i])); }
      else send("ctxmenu", st.path);   // empty space: menu for the folder itself
    });

    const parentOf = (p) => {
      const t = p.replace(/\\$/, ""); const i = t.lastIndexOf("\\");
      return i < 0 ? null : i === 2 ? t.slice(0, 3) : t.slice(0, i);
    };
    const navigate = (p, push) => {
      if (push) st.history.push(st.path);
      st.path = p; st.root = p; st.query = ""; input.value = ""; st.mode = "list"; st.sel = -1; st.searching = false;
      status.textContent = "Loading…";
      send("list", p);
    };
    backBtn.onclick = () => { const p = st.history.pop(); if (p) navigate(p, false); };
    upBtn.onclick = () => { const p = parentOf(st.path); if (p) navigate(p, true); };
    const renderCrumbs = () => {
      const parts = st.path.replace(/\\$/, "").split("\\");
      crumbs.replaceChildren();
      let acc = "";
      parts.forEach((p, i) => {
        acc = i === 0 ? p + "\\" : join(acc, p);
        const target = acc;
        const c = h("button", { class: "crumb", title: target }, p);
        c.onclick = () => { if (target !== st.path) navigate(target, true); };
        if (i) crumbs.append(h("span", { class: "sepr" }, "›"));
        crumbs.append(c);
      });
      crumbs.scrollLeft = crumbs.scrollWidth;
      backBtn.disabled = !st.history.length;
      upBtn.disabled = !parentOf(st.path);
    };

    let debounce;
    input.addEventListener("input", () => {
      st.query = input.value.trim();
      clearTimeout(debounce);
      if (!st.query) { st.mode = "list"; st.searching = false; st.items = st.listItems; apply(); return; }
      if (st.mode === "list") apply();   // instant local filter while Everything searches subfolders
      if (m.everything) {
        debounce = setTimeout(() => { st.searching = true; updateStatus(); send("search", ++st.searchId, st.root, st.query); }, 160);
      }
    });
    input.addEventListener("keydown", (e) => {
      if (e.key === "ArrowDown") { e.preventDefault(); body.focus(); select(Math.max(0, st.sel)); }
      else if (e.key === "Enter") { e.preventDefault(); if (st.rows.length) activate(Math.max(0, st.sel), e.ctrlKey); }
      else if (e.key === "Escape" && input.value) { e.preventDefault(); input.value = ""; input.dispatchEvent(new Event("input")); }
    });
    body.addEventListener("keydown", (e) => {
      const page = Math.max(1, Math.floor(body.clientHeight / ROW) - 1);
      const map = { ArrowDown: st.sel + 1, ArrowUp: st.sel - 1, PageDown: st.sel + page, PageUp: st.sel - page, Home: 0, End: st.rows.length - 1 };
      if (e.key in map && !e.altKey) { e.preventDefault(); select(map[e.key]); }
      else if (e.key === "Enter") { e.preventDefault(); activate(st.sel, e.ctrlKey); }
      else if (e.key === "Backspace" || (e.altKey && e.key === "ArrowUp")) { e.preventDefault(); upBtn.click(); }
      else if (e.altKey && e.key === "ArrowLeft") { e.preventDefault(); backBtn.click(); }
      else if (e.key.length === 1 && !e.ctrlKey && !e.altKey) input.focus();
    });
    const keyF = (e) => { if (e.ctrlKey && e.key.toLowerCase() === "f") { e.preventDefault(); input.focus(); input.select(); } };
    document.addEventListener("keydown", keyF);
    onCleanup(() => document.removeEventListener("keydown", keyF));

    const toItems = (arr) => arr.map(([name, dir, isDir, size, mtime, hidden]) => ({ name, dir, isDir: !!isDir, size, mtime, hidden: !!hidden }));
    const load = (lst) => {
      const same = lst.path === st.path, keepName = same && st.rows[st.sel] ? st.rows[st.sel].name : null, keepTop = body.scrollTop;
      Object.assign(st.icons, lst.icons || {});
      st.path = lst.path; st.root = lst.path; st.denied = lst.denied; st.listing = lst;
      st.listItems = st.items = toItems(lst.items);
      st.mode = "list";
      renderCrumbs();
      body.scrollTop = same ? keepTop : 0;
      apply();
      if (keepName) { const i = st.rows.findIndex((x) => x.name === keepName); if (i >= 0) select(i, false); }
      if (m.everything) send("sizes", st.path);
      const nm = $("#name");
      nm.textContent = lst.path.replace(/\\$/, "").split("\\").pop() || lst.path;
      nm.title = lst.path;
    };
    view = {
      listing: load,
      refresh: () => { if (st.mode === "list") send("list", st.path); else if (st.query) send("search", ++st.searchId, st.root, st.query); },
      sizes: (r) => {
        if (r.path !== st.path || !r.items) return;
        const sizes = new Map(r.items.map((x) => [x[0].toLowerCase(), x[3]]));
        for (const it of st.listItems) if (it.isDir) { const v = sizes.get(it.name.toLowerCase()); if (v != null && v >= 0) it.size = v; }
        if (st.mode === "list") apply();
      },
      results: (r) => {
        if (r.id !== st.searchId || !st.query) return;
        st.searching = false;
        if (r.error) { updateStatus(); return; }
        Object.assign(st.icons, r.icons || {});
        st.mode = "search"; st.total = r.total; st.items = toItems(r.items); st.sel = r.items.length ? 0 : -1;
        body.scrollTop = 0;
        apply();
      },
    };
    onCleanup(() => { view = null; clearTimeout(debounce); });

    const dirs = m.listing.items.filter((x) => x[2]).length;
    header(m, [`${fmtNum(dirs)} folders`, `${fmtNum(m.listing.items.length - dirs)} files`]);
    const meta = $("#meta"); if (meta.firstChild) meta.firstChild.remove();   // a folder's own "size" is meaningless
    requestAnimationFrame(() => {
      load(m.listing);
      if (!rs) return;
      if (rs.query) { input.value = rs.query; input.dispatchEvent(new Event("input")); }
      const i = st.rows.findIndex((x) => x.name === rs.sel);
      if (i >= 0) select(i, false);
      body.scrollTop = rs.top;
      body.focus();
    });
    return el;
  };
})();
