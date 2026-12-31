import pathlib
import re

root = pathlib.Path(__file__).resolve().parents[2]
reader_src = (root / "Sources" / "Search" / "Reader.swift").read_text(encoding="utf-8")


def swift_unescape_triple(text: str) -> str:
    """Convert Swift triple-quoted string literal escapes to runtime JS text."""
    # Replace \\x sequences safely in a single pass (Swift string literal unescaping).
    out = []
    i = 0
    n = len(text)
    while i < n:
        ch = text[i]
        if ch == "\\" and i + 1 < n:
            nxt = text[i + 1]
            if nxt == "\\":
                out.append("\\")
                i += 2
                continue
            if nxt == '"':
                out.append('"')
                i += 2
                continue
            if nxt == "n":
                out.append("\n")
                i += 2
                continue
            if nxt == "r":
                out.append("\r")
                i += 2
                continue
            if nxt == "t":
                out.append("\t")
                i += 2
                continue
        out.append(ch)
        i += 1
    return "".join(out)


def ext_triple(src: str, name: str) -> str:
    m = re.search(rf'static let {name} = """\n(.*?)\n    """', src, re.S)
    assert m, f"Could not extract triple-quoted Swift constant '{name}'"
    return swift_unescape_triple(m.group(1))


# Extract Reader CSS sheet cleanly, substituting Swift's `+ dark +` concatenation (fixes BUG-10).
m_dark = re.search(r'private static let dark = (.*?)\n\s*static let sheet', reader_src, re.S)
if m_dark:
    dark_parts = re.findall(r'"((?:[^"\\]|\\.)*)"', m_dark.group(1))
    reader_dark = "".join(p.replace('\\"', '"').replace("\\\\", "\\") for p in dark_parts)
else:
    reader_dark = (
        "color-scheme:dark;--r-ground:#1c1c1c;--r-ink:#e0e0e0;--r-quiet:#8a8a8a;"
        "--r-aside:#a8a8a8;--r-rule:#333;--r-code:#2a2a2a;--r-picture:brightness(.92)"
    )

m_sheet = re.search(r"static let sheet = \[(.*?)\]\.joined\(\)", reader_src, re.S)
assert m_sheet, "Could not extract Reader.sheet"
sheet_expr = re.sub(r'"\s*\+\s*dark\s*\+\s*"', reader_dark, m_sheet.group(1))
sheet_parts = re.findall(r'"((?:[^"\\]|\\.)*)"', sheet_expr)
reader_sheet = "".join(p.replace('\\"', '"').replace("\\\\", "\\") for p in sheet_parts)

# Verify BOTH dark selectors are populated (regression guard for BUG-10)
assert ":root:not([data-office-look=light]){color-scheme:dark;--r-ground:#1c1c1c" in reader_sheet, (
    "Reader prefers-color-scheme:dark block missing dark tokens"
)
assert ":root[data-office-look=dark]{color-scheme:dark;--r-ground:#1c1c1c" in reader_sheet, (
    "Reader [data-office-look=dark] block empty or missing dark tokens (BUG-10)"
)
reader_sheet = reader_sheet.replace(
    '-apple-system,BlinkMacSystemFont,sans-serif',
    '"Segoe UI Variable","Segoe UI",system-ui,sans-serif',
).replace('-apple-system,sans-serif', '"Segoe UI Variable","Segoe UI",system-ui,sans-serif')

# Extract Reader JS (chunked <= 9000 bytes to stay under MSVC C2026 raw-string limits).
m_script = re.search(r'static let script = present \+ """\n(.*?)\n    """', reader_src, re.S)
assert m_script, "Could not extract Reader.script"
present_js = ext_triple(reader_src, "present")
script_body = swift_unescape_triple(m_script.group(1))
script_js = present_js + "\n" + script_body

# Extract Curtain JS with full Swift escape unescaping (fixes BUG-11 double-escaped regexes).
curtain_src = (root / "Sources" / "Search" / "Curtain.swift").read_text(encoding="utf-8")
sheets_js = ext_triple(curtain_src, "sheets")
marks_js = ext_triple(curtain_src, "marks")
pattern_js = ext_triple(curtain_src, "pattern")

# Regression guards for BUG-11
assert r"\\s+" not in marks_js and r"\\n" not in marks_js and r"\\/\\*" not in marks_js, (
    "Double-escaped sequence left in kCurtainMarks (BUG-11)"
)
assert r"\\w-" not in pattern_js and r"\\d{3,}" not in pattern_js and r"\\s+" not in pattern_js, (
    "Double-escaped sequence left in kCurtainPattern (BUG-11)"
)

# Chunk helper matching chunk_literals.py for MSVC raw-string size safety.
def chunk_raw(text: str, tag: str, size: int = 9000) -> str:
    chunks = [text[i : i + size] for i in range(0, len(text), size)]
    for c in chunks:
        assert f'){tag}"' not in c, f"Delimiter collision for {tag}"
    return "\n    + ".join(f'std::string(R"{tag}({c}){tag}")' for c in chunks)


picker_js = r"""(function(){
  if (window.__searchPickerActive && window.__searchPickerStop) { window.__searchPickerStop(); return 'stopped'; }
  var pending = [];
  var armToken = null;
  var box = null, tip = null, cur = null;

  function ensureOverlay() {
    if (box) return;
    box = document.createElement('div');
    box.id = 'office-picker-box';
    box.style.cssText = 'position:fixed;z-index:2147483646;pointer-events:none;border:2px solid rgba(23,23,23,.9);background:rgba(23,23,23,.08);border-radius:4px;display:none;transition:all .06s ease-out;';
    tip = document.createElement('div');
    tip.style.cssText = 'position:absolute;top:-22px;left:0;font:500 11px "Segoe UI",system-ui,sans-serif;color:#fff;background:#171717;padding:2px 7px;border-radius:4px;white-space:nowrap;';
    box.appendChild(tip);
    (document.documentElement || document.body).appendChild(box);
  }
  function isSafeSelector(sel) {
    if (!sel || sel.length > 256) return false;
    var low = sel.toLowerCase();
    if (low === 'body' || low === 'html' || low === '*' || low === ':root') return false;
    if (/[{};<\\\x00-\x1f]/.test(sel)) return false;
    if (sel.indexOf('/*') >= 0 || sel.indexOf('*/') >= 0) return false;
    if (/@import|expression\(|url\(|javascript:/i.test(sel)) return false;
    return true;
  }
  function selectorOf(el) {
    if (!el || el === document.body || el === document.documentElement) return '';
    if (el.id && /^[a-zA-Z][\w-]{1,48}$/.test(el.id)) return '#' + CSS.escape(el.id);
    var parts = [], node = el;
    for (var d = 0; d < 5 && node && node !== document.body; d++, node = node.parentElement) {
      var seg = node.tagName.toLowerCase();
      var cls = (typeof node.className === 'string' ? node.className.trim().split(/\s+/) : [])
        .filter(function(c){ return /^[a-zA-Z][\w-]{2,29}$/.test(c) && !/\d{3,}/.test(c); }).slice(0,2);
      if (cls.length) seg += '.' + cls.map(CSS.escape).join('.');
      else if (node.parentElement) {
        var sibs = Array.prototype.filter.call(node.parentElement.children, function(s){ return s.tagName === node.tagName; });
        if (sibs.length > 1) seg += ':nth-of-type(' + (sibs.indexOf(node)+1) + ')';
      }
      parts.unshift(seg);
      try { if (document.querySelectorAll(parts.join(' > ')).length === 1) break; } catch(e){}
    }
    var res = parts.join(' > ');
    return isSafeSelector(res) ? res : '';
  }
  function onMove(e) {
    if (!window.__searchPickerActive) return;
    var el = document.elementFromPoint(e.clientX, e.clientY);
    if (!el || el === box || (box && box.contains(el)) || el === document.body || el === document.documentElement) {
      if (box) box.style.display = 'none';
      cur = null;
      return;
    }
    cur = el;
    ensureOverlay();
    var r = el.getBoundingClientRect();
    box.style.display = 'block';
    box.style.left = r.left + 'px'; box.style.top = r.top + 'px';
    box.style.width = r.width + 'px'; box.style.height = r.height + 'px';
    tip.textContent = selectorOf(el) + ' (click to hide, Esc to cancel)';
  }
  function cleanup(cancelled) {
    var wasActive = !!window.__searchPickerActive;
    window.__searchPickerActive = false;
    document.removeEventListener('mousemove', onMove, true);
    document.removeEventListener('click', onClick, true);
    document.removeEventListener('keydown', onKey, true);
    if (box && box.parentNode) box.parentNode.removeChild(box);
    box = null; tip = null; cur = null;
    if (wasActive && cancelled) pending.push({ cancelled: true });
  }
  function onClick(e) {
    if (!window.__searchPickerActive) return;
    e.preventDefault(); e.stopPropagation(); e.stopImmediatePropagation();
    if (cur) {
      var sel = selectorOf(cur);
      if (sel) {
        cur.style.setProperty('display', 'none', 'important');
        pending.push({
          selector: sel,
          label: (cur.getAttribute('aria-label') || cur.tagName.toLowerCase()),
          cancelled: false
        });
      }
    }
    cleanup(false);
  }
  function onKey(e) {
    if (window.__searchPickerActive && e.key === 'Escape') {
      e.preventDefault(); e.stopPropagation();
      cleanup(true);
    }
  }
  function start(token) {
    if (typeof token === 'string' && token.length > 0 && !armToken) armToken = token;
    pending.length = 0;
    window.__searchPickerActive = true;
    ensureOverlay();
    document.addEventListener('mousemove', onMove, true);
    document.addEventListener('click', onClick, true);
    document.addEventListener('keydown', onKey, true);
    return 'armed';
  }
  // Host-verified polling API (eliminates spoofable title side channel — BUG-02).
  window.__searchPickerArm = function(token) {
    if (typeof token !== 'string' || !token.length) return false;
    if (window.__searchPickerActive) cleanup(false);
    armToken = token;
    pending.length = 0;
    window.__searchPickerActive = true;
    ensureOverlay();
    document.addEventListener('mousemove', onMove, true);
    document.addEventListener('click', onClick, true);
    document.addEventListener('keydown', onKey, true);
    return true;
  };
  window.__searchPollHidden = function(token) {
    if (armToken && token !== armToken) return null;
    if (!pending.length) return { active: !!window.__searchPickerActive };
    var item = pending.shift();
    item.active = !!window.__searchPickerActive;
    return item;
  };
  window.__searchPickerStop = function() { cleanup(true); };
  return start(null);
})();"""

pip_js = r"""(async()=>{
  try {
    if (document.pictureInPictureElement) { await document.exitPictureInPicture(); return 'exit'; }
    var vids = Array.prototype.slice.call(document.querySelectorAll('video')).filter(function(v){ return v.readyState > 0 && v.getBoundingClientRect().width > 80; });
    vids.sort(function(a,b){ var ar=a.getBoundingClientRect(), br=b.getBoundingClientRect(); return br.width*br.height - ar.width*ar.height; });
    if (!vids.length) return 'none';
    if (!document.pictureInPictureEnabled) return 'unsupported';
    await vids[0].requestPictureInPicture();
    return 'entered';
  } catch(e) { return 'error:' + e.message; }
})()"""

dusk_js = r"""(function(on){
  var id = 'office-dusk';
  var el = document.getElementById(id);
  if (!on) { if (el) el.remove(); return; }
  if (!el) {
    el = document.createElement('style'); el.id = id;
    el.textContent = 'html{filter:invert(0.92) hue-rotate(180deg) !important;background:#1c1c1c !important;}img,video,picture,canvas,iframe,[style*="background-image"]{filter:invert(1) hue-rotate(180deg) !important;}';
    (document.head || document.documentElement).appendChild(el);
  }
})"""

# Delimiter collision checks
for tag, text in [
    ("SRCSS", reader_sheet),
    ("SCJS", sheets_js),
    ("SCMK", marks_js),
    ("SCPT", pattern_js),
    ("SCPK", picker_js),
    ("SPIP", pip_js),
    ("SDUSK", dusk_js),
]:
    assert f'){tag}"' not in text, f"Delimiter collision for {tag}"

assert "__SEARCH_HIDE__" not in picker_js and "document.title" not in picker_js, (
    "document.title spoofing channel must not exist in kCurtainPicker (BUG-02)"
)

reader_chunks_cpp = chunk_raw(reader_sheet, "SRCSS", 9000) if len(reader_sheet) > 9000 else f'R"SRCSS({reader_sheet})SRCSS"'
script_chunks_cpp = chunk_raw(script_js, "SRJS", 9000)

out = f"""// Auto-extracted verbatim Tier-0 JS payloads from Sources/Search/Reader.swift & Curtain.swift.
// Re-run windows/tools/extract_scripts.py after syncing upstream Sources/.
// Security note (BUG-02): document.title='__SEARCH_HIDE__:' has been removed completely.
// Use kCurtainPicker + window.__searchPickerArm(nonce) / window.__searchPollHidden(nonce)
// (or search_js::makePickerStartScript / makePickerPollScript) instead.
#pragma once
#include <string>
#include <string_view>

namespace search_js {{

inline const char* kReaderSheet = R"SRCSS({reader_sheet})SRCSS";

inline const std::string& kReaderScriptStr() {{
    static const std::string s = {script_chunks_cpp};
    return s;
}}

inline const char* kCurtainSheets = R"SCJS({sheets_js})SCJS";

inline const char* kCurtainMarks = R"SCMK({marks_js})SCMK";

inline const char* kCurtainPattern = R"SCPT({pattern_js})SCPT";

inline const char* kCurtainPicker = R"SCPK(
{picker_js}
)SCPK";

inline const char* kPiPToggleScript = R"SPIP(
{pip_js}
)SPIP";

inline const char* kDuskStyleScript = R"SDUSK(
{dusk_js}
)SDUSK";

// Helper builders for nonce-armed element picker (eliminates BUG-02 document.title spoofing).
// Caller supplies a per-session random nonce and only accepts results while tab->pickerActive is true.
inline std::string makePickerStartScript(std::string_view escapedJsonToken) {{
    std::string js = "if (window.__searchPickerActive && window.__searchPickerStop) {{ window.__searchPickerStop(); 'stopped'; }} else {{\\n";
    js += kCurtainPicker;
    js += "\\nwindow.__searchPickerArm && window.__searchPickerArm(";
    js.append(escapedJsonToken);
    js += "); 'armed';\\n}}";
    return js;
}}

inline std::string makePickerPollScript(std::string_view escapedJsonToken) {{
    std::string js = "window.__searchPollHidden ? window.__searchPollHidden(";
    js.append(escapedJsonToken);
    js += ") : null;";
    return js;
}}

}} // namespace search_js
"""

dest = root / "windows" / "src" / "search_scripts.h"
dest.write_text(out, encoding="utf-8", newline="\n")
print(
    f"Wrote {dest}: {len(out)} bytes "
    f"(sheet={len(reader_sheet)}, script={len(script_js)}, sheets={len(sheets_js)}, "
    f"marks={len(marks_js)}, pattern={len(pattern_js)}, picker={len(picker_js)})"
)
