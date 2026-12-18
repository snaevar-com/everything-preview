// Renders the viewer (viewer/*) in headless Chromium with the files in tests/samples and saves
// the pictures used in the README to docs/screenshots/. It stands in for the native side: it
// builds the same "show" messages src/content.cpp would send and serves the sample files at
// https://file.preview/. The pictures therefore show the preview pane's content, not Everything's
// window around it; folder previews are left out because their icons come from Windows.
//   node tests/screenshots.js        (needs the "playwright" package and its Chromium)
const fs = require("fs"), path = require("path");
const { chromium } = require("playwright");

const root = path.dirname(__dirname), samples = path.join(__dirname, "samples"), out = path.join(root, "docs", "screenshots");
const KINDS = { py: ["code", "python"], md: ["markdown", "markdown"], csv: ["csv", "csv"], json: ["json", "json"],
                log: ["text", "log"], html: ["html", "xml"], svg: ["svg", "xml"] };
const MIME = { html: "text/html", js: "text/javascript", css: "text/css", svg: "image/svg+xml", md: "text/plain" };

function zipEntries(buf) {   // the central directory, like ZipList in src/content.cpp
  const list = [];
  let p = buf.lastIndexOf(Buffer.from([0x50, 0x4b, 5, 6]));
  p = buf.readUInt32LE(p + 16);
  while (buf.readUInt32LE(p) === 0x02014b50) {
    const time = buf.readUInt16LE(p + 12), date = buf.readUInt16LE(p + 14), nl = buf.readUInt16LE(p + 28);
    const two = (n) => String(n).padStart(2, "0");
    list.push([buf.toString("utf8", p + 46, p + 46 + nl), buf.readUInt32LE(p + 24), buf.readUInt32LE(p + 20),
      `${1980 + (date >> 9)}-${two((date >> 5) & 15)}-${two(date & 31)} ${two(time >> 11)}:${two((time >> 5) & 63)}`, 0]);
    p += 46 + nl + buf.readUInt16LE(p + 30) + buf.readUInt16LE(p + 32);
  }
  return list;
}

function message(name, theme) {
  const file = path.join(samples, name), st = fs.statSync(file), ext = path.extname(name).slice(1).toLowerCase();
  const m = { type: "show", name, path: "C:\\Projects\\everything-preview\\" + name, ext, theme, size: st.size,
              mtime: Date.UTC(2026, 10, 22, 14, 30), url: "https://file.preview/" + encodeURIComponent(name) };
  if (ext === "zip") return { ...m, kind: "archive", entries: zipEntries(fs.readFileSync(file)), icon: "" };
  const text = fs.readFileSync(file, "utf8");
  return { ...m, kind: KINDS[ext][0], lang: KINDS[ext][1], text, encoding: /[^\x00-\x7f]/.test(text) ? "UTF-8" : "ASCII",
           eol: text.includes("\r\n") ? "CRLF" : "LF", truncated: false };
}

(async () => {
  fs.mkdirSync(out, { recursive: true });
  const browser = await chromium.launch();
  const shots = [["sample.py", "code", "dark"], ["README.md", "markdown", "light"], ["cities.csv", "csv", "light"],
                 ["package.json", "json", "light"], ["server.log", "log", "dark"], ["bundle.zip", "archive", "light"]];
  const page = await browser.newPage({ viewport: { width: 860, height: 560 }, deviceScaleFactor: 2 });
  const serve = (dir) => (r) => {
    const f = path.join(dir, decodeURIComponent(new URL(r.request().url()).pathname));
    r.fulfill({ body: fs.readFileSync(f), contentType: MIME[path.extname(f).slice(1)] || "application/octet-stream" });
  };
  await page.route("https://app.preview/**", serve(path.join(root, "viewer")));
  await page.route("https://file.preview/**", serve(samples));
  await page.goto("https://app.preview/index.html");
  for (const [name, label, theme] of shots) {
    await page.evaluate((m) => window.preview(m), message(name, theme));
    await page.waitForTimeout(500);
    await page.screenshot({ path: path.join(out, `${label}.png`) });
    console.log(`${label}.png`);
  }
  await browser.close();
})();
