// Shared between the preview handler DLL and the installer: the single source
// of truth for which extensions we register and how each one is rendered.
#pragma once
#include <wchar.h>

enum class Kind {
    Code,      // syntax highlighted source (lang = highlight.js language id)
    Text,      // plain text / logs
    Markdown,
    Html,
    Svg,
    Json,
    Csv,
    Image,     // decoded by the browser engine
    WicImage,  // decoded natively via WIC / shell thumbnails (tiff, heic, raw...)
    Video,
    Audio,
    Pdf,
    Font,
    Zip,
    Tar,
    Pe,        // exe / dll: version info + icon + hex
    Binary,    // generic info card + hex dump
};

struct FileType { const wchar_t* ext; Kind kind; const char* lang; };

static const FileType kFileTypes[] = {
    // ---- code ----
    {L"c", Kind::Code, "c"}, {L"h", Kind::Code, "cpp"},
    {L"cpp", Kind::Code, "cpp"}, {L"cc", Kind::Code, "cpp"}, {L"cxx", Kind::Code, "cpp"},
    {L"hpp", Kind::Code, "cpp"}, {L"hh", Kind::Code, "cpp"}, {L"hxx", Kind::Code, "cpp"},
    {L"inl", Kind::Code, "cpp"}, {L"ino", Kind::Code, "cpp"}, {L"cu", Kind::Code, "cpp"},
    {L"cs", Kind::Code, "csharp"}, {L"csx", Kind::Code, "csharp"},
    {L"java", Kind::Code, "java"}, {L"kt", Kind::Code, "kotlin"}, {L"kts", Kind::Code, "kotlin"},
    {L"scala", Kind::Code, "scala"}, {L"sc", Kind::Code, "scala"},
    {L"go", Kind::Code, "go"}, {L"rs", Kind::Code, "rust"}, {L"swift", Kind::Code, "swift"},
    {L"m", Kind::Code, "objectivec"}, {L"mm", Kind::Code, "objectivec"},
    {L"py", Kind::Code, "python"}, {L"pyw", Kind::Code, "python"}, {L"pyi", Kind::Code, "python"},
    {L"rb", Kind::Code, "ruby"}, {L"rake", Kind::Code, "ruby"}, {L"gemspec", Kind::Code, "ruby"},
    {L"php", Kind::Code, "php"}, {L"pl", Kind::Code, "perl"}, {L"pm", Kind::Code, "perl"},
    {L"lua", Kind::Code, "lua"}, {L"r", Kind::Code, "r"}, {L"dart", Kind::Code, "dart"},
    {L"ex", Kind::Code, "elixir"}, {L"exs", Kind::Code, "elixir"},
    {L"erl", Kind::Code, "erlang"}, {L"hrl", Kind::Code, "erlang"},
    {L"hs", Kind::Code, "haskell"}, {L"clj", Kind::Code, "clojure"}, {L"cljs", Kind::Code, "clojure"},
    {L"edn", Kind::Code, "clojure"}, {L"fs", Kind::Code, "fsharp"}, {L"fsx", Kind::Code, "fsharp"},
    {L"fsi", Kind::Code, "fsharp"}, {L"ml", Kind::Code, "ocaml"}, {L"mli", Kind::Code, "ocaml"},
    {L"jl", Kind::Code, "julia"}, {L"groovy", Kind::Code, "groovy"}, {L"gradle", Kind::Code, "gradle"},
    {L"js", Kind::Code, "javascript"}, {L"mjs", Kind::Code, "javascript"}, {L"cjs", Kind::Code, "javascript"},
    {L"jsx", Kind::Code, "javascript"}, {L"ts", Kind::Code, "typescript"}, {L"mts", Kind::Code, "typescript"},
    {L"cts", Kind::Code, "typescript"}, {L"tsx", Kind::Code, "typescript"},
    {L"vue", Kind::Code, "xml"}, {L"svelte", Kind::Code, "xml"}, {L"astro", Kind::Code, "xml"},
    {L"cshtml", Kind::Code, "xml"}, {L"razor", Kind::Code, "xml"},
    {L"css", Kind::Code, "css"}, {L"scss", Kind::Code, "scss"}, {L"sass", Kind::Code, "scss"},
    {L"less", Kind::Code, "less"},
    {L"xml", Kind::Code, "xml"}, {L"xsd", Kind::Code, "xml"}, {L"xsl", Kind::Code, "xml"},
    {L"xslt", Kind::Code, "xml"}, {L"xaml", Kind::Code, "xml"}, {L"csproj", Kind::Code, "xml"},
    {L"vbproj", Kind::Code, "xml"}, {L"vcxproj", Kind::Code, "xml"}, {L"fsproj", Kind::Code, "xml"},
    {L"props", Kind::Code, "xml"}, {L"targets", Kind::Code, "xml"}, {L"nuspec", Kind::Code, "xml"},
    {L"config", Kind::Code, "xml"}, {L"manifest", Kind::Code, "xml"}, {L"resx", Kind::Code, "xml"},
    {L"plist", Kind::Code, "xml"}, {L"wsdl", Kind::Code, "xml"}, {L"kml", Kind::Code, "xml"},
    {L"gpx", Kind::Code, "xml"}, {L"rss", Kind::Code, "xml"}, {L"atom", Kind::Code, "xml"},
    {L"yaml", Kind::Code, "yaml"}, {L"yml", Kind::Code, "yaml"}, {L"toml", Kind::Code, "ini"},
    {L"ini", Kind::Code, "ini"}, {L"cfg", Kind::Code, "ini"}, {L"conf", Kind::Code, "ini"},
    {L"inf", Kind::Code, "ini"}, {L"reg", Kind::Code, "ini"}, {L"editorconfig", Kind::Code, "ini"},
    {L"gitconfig", Kind::Code, "ini"}, {L"properties", Kind::Code, "properties"},
    {L"sh", Kind::Code, "bash"}, {L"bash", Kind::Code, "bash"}, {L"zsh", Kind::Code, "bash"},
    {L"ksh", Kind::Code, "bash"}, {L"fish", Kind::Code, "bash"},
    {L"ps1", Kind::Code, "powershell"}, {L"psm1", Kind::Code, "powershell"}, {L"psd1", Kind::Code, "powershell"},
    {L"bat", Kind::Code, "dos"}, {L"cmd", Kind::Code, "dos"},
    {L"sql", Kind::Code, "sql"}, {L"graphql", Kind::Code, "graphql"}, {L"gql", Kind::Code, "graphql"},
    {L"dockerfile", Kind::Code, "dockerfile"}, {L"mk", Kind::Code, "makefile"}, {L"mak", Kind::Code, "makefile"},
    {L"cmake", Kind::Code, "cmake"}, {L"proto", Kind::Code, "protobuf"},
    {L"tex", Kind::Code, "latex"}, {L"sty", Kind::Code, "latex"}, {L"bib", Kind::Code, "latex"},
    {L"diff", Kind::Code, "diff"}, {L"patch", Kind::Code, "diff"},
    {L"vb", Kind::Code, "vbnet"}, {L"vbs", Kind::Code, "vbnet"}, {L"bas", Kind::Code, "vbnet"},
    {L"asm", Kind::Code, "x86asm"}, {L"nasm", Kind::Code, "x86asm"},
    {L"wat", Kind::Code, "wasm"}, {L"glsl", Kind::Code, "glsl"}, {L"hlsl", Kind::Code, "glsl"},
    {L"frag", Kind::Code, "glsl"}, {L"vert", Kind::Code, "glsl"}, {L"shader", Kind::Code, "glsl"},
    {L"pas", Kind::Code, "delphi"}, {L"dpr", Kind::Code, "delphi"},
    {L"f90", Kind::Code, "fortran"}, {L"f95", Kind::Code, "fortran"}, {L"tcl", Kind::Code, "tcl"},
    {L"coffee", Kind::Code, "coffeescript"}, {L"elm", Kind::Code, "elm"}, {L"nix", Kind::Code, "nix"},
    {L"hbs", Kind::Code, "handlebars"}, {L"handlebars", Kind::Code, "handlebars"}, {L"twig", Kind::Code, "twig"},
    {L"vim", Kind::Code, "vim"}, {L"awk", Kind::Code, "awk"}, {L"adoc", Kind::Code, "asciidoc"},
    {L"zig", Kind::Code, "rust"}, {L"sln", Kind::Code, "plaintext"}, {L"lock", Kind::Code, "plaintext"},
    {L"gitignore", Kind::Code, "bash"}, {L"gitattributes", Kind::Code, "bash"},
    {L"dockerignore", Kind::Code, "bash"}, {L"npmrc", Kind::Code, "ini"}, {L"env", Kind::Code, "bash"},
    {L"ipynb", Kind::Json, "json"},
    // ---- plain text ----
    {L"txt", Kind::Text, "plaintext"}, {L"text", Kind::Text, "plaintext"}, {L"log", Kind::Text, "log"},
    {L"nfo", Kind::Text, "plaintext"}, {L"diz", Kind::Text, "plaintext"}, {L"rst", Kind::Text, "plaintext"},
    {L"srt", Kind::Text, "plaintext"}, {L"vtt", Kind::Text, "plaintext"}, {L"lrc", Kind::Text, "plaintext"},
    {L"ass", Kind::Text, "plaintext"}, {L"lst", Kind::Text, "plaintext"}, {L"out", Kind::Text, "log"},
    {L"pem", Kind::Text, "plaintext"}, {L"crt", Kind::Text, "plaintext"}, {L"pub", Kind::Text, "plaintext"},
    {L"asc", Kind::Text, "plaintext"}, {L"sum", Kind::Text, "plaintext"}, {L"mod", Kind::Text, "plaintext"},
    {L"org", Kind::Text, "plaintext"}, {L"me", Kind::Text, "plaintext"},
    // ---- documents ----
    {L"md", Kind::Markdown, "markdown"}, {L"markdown", Kind::Markdown, "markdown"},
    {L"mdown", Kind::Markdown, "markdown"}, {L"mkd", Kind::Markdown, "markdown"}, {L"mdx", Kind::Markdown, "markdown"},
    {L"html", Kind::Html, "xml"}, {L"htm", Kind::Html, "xml"}, {L"xhtml", Kind::Html, "xml"},
    {L"svg", Kind::Svg, "xml"},
    {L"json", Kind::Json, "json"}, {L"jsonc", Kind::Json, "json"}, {L"json5", Kind::Json, "json"},
    {L"geojson", Kind::Json, "json"}, {L"webmanifest", Kind::Json, "json"}, {L"har", Kind::Json, "json"},
    {L"jsonl", Kind::Code, "json"}, {L"ndjson", Kind::Code, "json"},
    {L"csv", Kind::Csv, "csv"}, {L"tsv", Kind::Csv, "tsv"}, {L"tab", Kind::Csv, "tsv"},
    {L"pdf", Kind::Pdf, ""},
    // ---- images ----
    {L"png", Kind::Image, ""}, {L"jpg", Kind::Image, ""}, {L"jpeg", Kind::Image, ""},
    {L"jpe", Kind::Image, ""}, {L"jfif", Kind::Image, ""}, {L"gif", Kind::Image, ""},
    {L"webp", Kind::Image, ""}, {L"avif", Kind::Image, ""}, {L"bmp", Kind::Image, ""},
    {L"dib", Kind::Image, ""}, {L"ico", Kind::Image, ""}, {L"cur", Kind::Image, ""}, {L"apng", Kind::Image, ""},
    {L"tif", Kind::WicImage, ""}, {L"tiff", Kind::WicImage, ""}, {L"heic", Kind::WicImage, ""},
    {L"heif", Kind::WicImage, ""}, {L"hif", Kind::WicImage, ""}, {L"jxl", Kind::WicImage, ""},
    {L"jxr", Kind::WicImage, ""}, {L"wdp", Kind::WicImage, ""}, {L"dds", Kind::WicImage, ""},
    {L"dng", Kind::WicImage, ""}, {L"cr2", Kind::WicImage, ""}, {L"cr3", Kind::WicImage, ""},
    {L"nef", Kind::WicImage, ""}, {L"nrw", Kind::WicImage, ""}, {L"arw", Kind::WicImage, ""},
    {L"orf", Kind::WicImage, ""}, {L"rw2", Kind::WicImage, ""}, {L"raf", Kind::WicImage, ""},
    {L"pef", Kind::WicImage, ""}, {L"srw", Kind::WicImage, ""}, {L"psd", Kind::WicImage, ""},
    {L"tga", Kind::WicImage, ""}, {L"exr", Kind::WicImage, ""}, {L"hdr", Kind::WicImage, ""},
    // ---- media (only formats the Chromium engine can actually play) ----
    {L"mp4", Kind::Video, ""}, {L"m4v", Kind::Video, ""}, {L"webm", Kind::Video, ""},
    {L"mov", Kind::Video, ""}, {L"mkv", Kind::Video, ""}, {L"ogv", Kind::Video, ""}, {L"3gp", Kind::Video, ""},
    {L"mp3", Kind::Audio, ""}, {L"wav", Kind::Audio, ""}, {L"ogg", Kind::Audio, ""},
    {L"oga", Kind::Audio, ""}, {L"opus", Kind::Audio, ""}, {L"flac", Kind::Audio, ""},
    {L"m4a", Kind::Audio, ""}, {L"aac", Kind::Audio, ""}, {L"weba", Kind::Audio, ""},
    // ---- fonts ----
    {L"ttf", Kind::Font, ""}, {L"otf", Kind::Font, ""}, {L"woff", Kind::Font, ""}, {L"woff2", Kind::Font, ""},
    // ---- archives ----
    {L"zip", Kind::Zip, ""}, {L"jar", Kind::Zip, ""}, {L"war", Kind::Zip, ""}, {L"ear", Kind::Zip, ""},
    {L"apk", Kind::Zip, ""}, {L"aab", Kind::Zip, ""}, {L"xpi", Kind::Zip, ""}, {L"nupkg", Kind::Zip, ""},
    {L"snupkg", Kind::Zip, ""}, {L"vsix", Kind::Zip, ""}, {L"whl", Kind::Zip, ""}, {L"epub", Kind::Zip, ""},
    {L"appx", Kind::Zip, ""}, {L"msix", Kind::Zip, ""}, {L"appxbundle", Kind::Zip, ""},
    {L"msixbundle", Kind::Zip, ""}, {L"kmz", Kind::Zip, ""}, {L"cbz", Kind::Zip, ""}, {L"ipa", Kind::Zip, ""},
    {L"aar", Kind::Zip, ""}, {L"tar", Kind::Tar, ""},
    {L"7z", Kind::Binary, ""}, {L"rar", Kind::Binary, ""}, {L"gz", Kind::Binary, ""}, {L"tgz", Kind::Binary, ""},
    {L"bz2", Kind::Binary, ""}, {L"xz", Kind::Binary, ""}, {L"zst", Kind::Binary, ""}, {L"cab", Kind::Binary, ""},
    // ---- executables ----
    {L"exe", Kind::Pe, ""}, {L"dll", Kind::Pe, ""}, {L"sys", Kind::Pe, ""}, {L"ocx", Kind::Pe, ""},
    {L"cpl", Kind::Pe, ""}, {L"scr", Kind::Pe, ""}, {L"drv", Kind::Pe, ""}, {L"efi", Kind::Pe, ""},
    {L"mui", Kind::Pe, ""}, {L"winmd", Kind::Pe, ""}, {L"node", Kind::Pe, ""},
    // ---- other binaries ----
    {L"bin", Kind::Binary, ""}, {L"dat", Kind::Binary, ""}, {L"dmp", Kind::Binary, ""},
    {L"obj", Kind::Binary, ""}, {L"o", Kind::Binary, ""}, {L"lib", Kind::Binary, ""}, {L"a", Kind::Binary, ""},
    {L"so", Kind::Binary, ""}, {L"dylib", Kind::Binary, ""}, {L"class", Kind::Binary, ""},
    {L"pyc", Kind::Binary, ""}, {L"wasm", Kind::Binary, ""}, {L"db", Kind::Binary, ""},
    {L"sqlite", Kind::Binary, ""}, {L"sqlite3", Kind::Binary, ""}, {L"pak", Kind::Binary, ""},
    {L"pdb", Kind::Binary, ""}, {L"msi", Kind::Binary, ""}, {L"pcap", Kind::Binary, ""},
};

inline const FileType* FindFileType(const wchar_t* ext) {
    if (!ext) return nullptr;
    if (*ext == L'.') ++ext;
    for (const auto& t : kFileTypes)
        if (_wcsicmp(t.ext, ext) == 0) return &t;
    return nullptr;
}

// {7A3E5C21-4B8D-4F2A-9C61-E5D2B8A4F013}
#define EP_CLSID_STR L"{7A3E5C21-4B8D-4F2A-9C61-E5D2B8A4F013}"
static const GUID CLSID_EverythingPreview =
    {0x7a3e5c21, 0x4b8d, 0x4f2a, {0x9c, 0x61, 0xe5, 0xd2, 0xb8, 0xa4, 0xf0, 0x13}};
#define EP_PREVIEW_SHELLEX L"{8895b1c6-b41f-4c1c-a562-0d564250836f}"
#define EP_PRODUCT L"Everything Preview"
#define EP_VERSION L"1.0.0"
