// Domain: markdown
#include "velox/markdown/page.h"

#include <nlohmann/json.hpp>

namespace velox::markdown {
namespace {

using Json = nlohmann::json;

constexpr std::string_view kStyle = R"(
body { margin: 0; padding: 16px 28px 60vh; background: var(--background); color: var(--foreground);
  font: 15px/1.75 "Yu Gothic UI", "Meiryo", system-ui, sans-serif; overflow-wrap: break-word; }
h1, h2 { border-bottom: 1px solid var(--panel_border); padding-bottom: .25em; }
h1, h2, h3, h4, h5, h6 { line-height: 1.35; margin: 1.4em 0 .6em; }
a { color: var(--accent); }
code, pre { font-family: "Cascadia Mono", "BIZ UDGothic", Consolas, monospace; font-size: .92em; }
code { background: var(--panel); padding: .1em .35em; border-radius: 4px; }
pre { background: var(--panel); padding: 12px 14px; border-radius: 6px; overflow-x: auto;
  line-height: 1.5; }
pre code { background: none; padding: 0; }
blockquote { margin: 1em 0; padding: 0 1em; border-left: 3px solid var(--panel_border);
  color: var(--muted); }
table { border-collapse: collapse; display: block; overflow-x: auto; }
th, td { border: 1px solid var(--panel_border); padding: .35em .8em; text-align: left; }
th { background: var(--panel); }
.center { text-align: center; } .right { text-align: right; }
.task { list-style: none; } .task input { margin: 0 .5em 0 -1.4em; }
img { max-width: 100%; }
hr { border: 0; border-top: 1px solid var(--panel_border); margin: 2em 0; }
::selection { background: var(--selection); }
::-webkit-scrollbar { width: 12px; height: 12px; }
::-webkit-scrollbar-thumb { background: var(--scrollbar); border-radius: 6px;
  border: 3px solid var(--background); }
)";

// 送り手と受け手の決まりは page.h の関数と同じ。
constexpr std::string_view kScript = R"(
const doc = document.getElementById('doc');
const view = document.scrollingElement;
let quiet = 0;
function section(html) {
  const out = document.createElement('section');
  out.innerHTML = html;
  return out;
}
function tell(value) { chrome.webview.postMessage(JSON.stringify(value)); }
function at(line) {
  const all = doc.children;
  let i = 0;
  while (i + 1 < all.length && all[i + 1].line <= line) ++i;
  if (!all.length) return 0;
  const next = all[i + 1];
  const top = all[i].offsetTop;
  const bottom = next ? next.offsetTop : top + all[i].offsetHeight;
  const span = next ? next.line - all[i].line : 1;
  const part = Math.min(Math.max((line - all[i].line) / Math.max(span, 1), 0), 1);
  return i === 0 && line <= all[0].line ? 0 : top + (bottom - top) * part;
}
function line() {
  const all = doc.children;
  const y = view.scrollTop;
  let i = 0;
  while (i + 1 < all.length && all[i + 1].offsetTop <= y) ++i;
  if (!all.length) return 0;
  const next = all[i + 1];
  const top = all[i].offsetTop;
  const height = (next ? next.offsetTop : top + all[i].offsetHeight) - top;
  const span = next ? next.line - all[i].line : 1;
  return all[i].line + span * Math.min(Math.max((y - top) / Math.max(height, 1), 0), 1);
}
chrome.webview.addEventListener('message', (event) => {
  const m = event.data;
  if (m.type === 'patch') {
    for (let i = 0; i < m.removed; ++i) doc.children[m.at].remove();
    const before = doc.children[m.at] || null;
    for (const html of m.html) doc.insertBefore(section(html), before);
    m.lines.forEach((value, i) => { doc.children[i].line = value; });
  } else if (m.type === 'scroll') {
    quiet = performance.now() + 150;
    view.scrollTop = at(m.line);
  } else if (m.type === 'look') {
    for (const [name, value] of m.colors)
      document.documentElement.style.setProperty('--' + name, value);
    document.querySelector('base').href = m.base;
  }
});
addEventListener('scroll', () => {
  if (performance.now() > quiet) tell({line: line()});
}, {passive: true});
addEventListener('click', (event) => {
  const link = event.target.closest('a');
  if (!link) return;
  event.preventDefault();
  const target = link.getAttribute('href');
  if (!target) return;
  if (!target.startsWith('#')) { tell({open: target}); return; }
  const place = document.getElementById(decodeURIComponent(target.slice(1)));
  if (place) place.scrollIntoView();
});
)";

std::string head(std::string_view title, const Colors& colors, std::string_view base,
                 std::string_view script_rule) {
    std::string safe;
    for (const char c : title) safe += c == '<' ? "&lt;" : c == '&' ? "&amp;" : std::string(1, c);
    std::string out = "<!doctype html><html><head><meta charset=\"utf-8\"><title>" + safe +
                      "</title><meta http-equiv=\"Content-Security-Policy\" content=\"default-src "
                      "'none'; img-src https: file: data:; style-src 'unsafe-inline'; script-src " +
                      std::string(script_rule) + "\"><base href=\"" + std::string(base) +
                      "\"><style>:root {";
    for (const auto& [name, value] : colors) out += "--" + name + ": " + value + ";";
    out += "}" + std::string(kStyle);
    for (const auto& [name, value] : colors) out += "." + name + " { color: var(--" + name + "); }";
    return out + "</style></head><body><main id=\"doc\">";
}

} // namespace

std::string live_page(std::string_view title, const Colors& colors, std::string_view base) {
    // ページの中身はすべて自分で作り、本文の文字は後から知らせで届くので、印は決まったものでよい。
    return head(title, colors, base, "'nonce-velox'") + "</main><script nonce=\"velox\">" +
           std::string(kScript) + "</script></body></html>";
}

std::string still_page(std::string_view title, const Colors& colors, std::string_view base,
                       std::span<const Block> blocks) {
    std::string out = head(title, colors, base, "'none'");
    for (const auto& block : blocks) out += "<section>" + block.html + "</section>\n";
    return out + "</main></body></html>";
}

std::string patch_message(const Patch& patch, std::span<const Block> blocks,
                          std::span<const std::size_t> lines) {
    Json html = Json::array();
    for (std::size_t i = patch.at; i < patch.at + patch.added; ++i) html.push_back(blocks[i].html);
    return Json{{"type", "patch"},
                {"at", patch.at},
                {"removed", patch.removed},
                {"html", std::move(html)},
                {"lines", lines}}
        .dump(-1, ' ', false, Json::error_handler_t::replace);
}

std::string scroll_message(double line) { return Json{{"type", "scroll"}, {"line", line}}.dump(); }

std::string look_message(const Colors& colors, std::string_view base) {
    return Json{{"type", "look"}, {"colors", colors}, {"base", base}}.dump();
}

PageEvent parse_event(std::string_view json) {
    PageEvent out;
    const auto value = Json::parse(json, nullptr, false);
    if (!value.is_object()) return out;
    if (const auto line = value.find("line"); line != value.end() && line->is_number())
        out.line = line->get<double>();
    if (const auto open = value.find("open"); open != value.end() && open->is_string())
        out.open = open->get<std::string>();
    return out;
}

} // namespace velox::markdown
