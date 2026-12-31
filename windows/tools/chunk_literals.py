import pathlib
import re

root = pathlib.Path(__file__).resolve().parents[1] / "src"

def split_var(path: pathlib.Path, var: str, tag: str):
    txt = path.read_text(encoding="utf-8")
    pat = re.compile(rf'inline const char\* {var} = R"{tag}\((.*?)\){tag}";', re.S)
    m = pat.search(txt)
    if not m:
        print(f"SKIP {path.name}::{var} (not found)")
        return
    body = m.group(1)
    chunks = [body[i:i+9000] for i in range(0, len(body), 9000)]
    if "#include <string>" not in txt:
        txt = txt.replace("#pragma once\n", "#pragma once\n#include <string>\n", 1)
    m = pat.search(txt)
    joined = "\n    + ".join(f'std::string(R"{tag}({c}){tag}")' for c in chunks)
    repl = f'inline const std::string& {var}Str() {{\n    static const std::string s = {joined};\n    return s;\n}}'
    txt = txt[:m.start()] + repl + txt[m.end():]
    path.write_text(txt, encoding="utf-8")
    print(f"Chunked {path.name}::{var} into {len(chunks)} chunks ({len(body)} bytes)")

split_var(root / "search_scripts.h", "kReaderScript", "SRJS")
split_var(root / "search_internal_pages.h", "kInternalHtml", "SHTML")
