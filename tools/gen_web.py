#!/usr/bin/env python3
"""Builds the device's page: firmware/web/{index.html,style.css,app.js,icons.json} and the logo become
one gzip file in firmware/main/www/. Without a time in it, so the same sources give the same bytes.
Every language becomes a script next to it, <lang>.js.gz, from firmware/web/lang/<lang>.json: the
Polish text is the key. The page has the keys once, in the order of the texts in every script.
A missing or left over text, or a lost {0}, stops the build.

    python3 tools/gen_web.py [--html FILE]     FILE also gets the plain page
    python3 tools/gen_web.py --missing de      texts still to translate
"""
import argparse
import base64
import gzip
import hashlib
import io
import json
import re
from pathlib import Path
from urllib.parse import quote

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "firmware" / "web"
OUT = ROOT / "firmware" / "main" / "www"
LANGS = ("en", "de", "el", "es", "fr", "it", "nl", "ru")          # Polish needs no words
LOGO = ROOT / "docs" / "assets" / "wayven-multi-mesh-logo-dark.svg"


def icons():
    out = []
    for name, body in sorted(json.loads((SRC / "icons.json").read_text(encoding="utf-8")).items()):
        body = body.replace('fill="#000"', 'fill="currentColor"').replace('fill="#fff"', 'style="fill:var(--surface)"')
        body = body.replace('stroke="#fff"', 'style="stroke:var(--surface)"')
        out.append(f'<symbol id="i-{name}" viewBox="0 0 24 24">{body}</symbol>')
    return "".join(out)


def logo():
    svg = re.sub(r"<\?xml[^>]*>|<title>.*?</title>", "", LOGO.read_text(encoding="utf-8"), flags=re.S)
    svg = re.sub(r'\s(width|height)="[^"]*"', "", svg, count=2)
    return svg.replace('fill="#FFFFFF"', 'fill="currentColor"').replace('fill="#FF8A2B"', 'class="mm"').strip()


def favicon():
    orange = re.search(r'<path fill="#FD7304"[^>]*/>', LOGO.read_text(encoding="utf-8")).group(0)
    return "data:image/svg+xml," + quote(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 330 322">{orange}</svg>', safe="")


def build(keys):
    read = lambda n: (SRC / n).read_text(encoding="utf-8")
    css = re.sub(r"\s*\n\s*", "\n", re.sub(r"/\*.*?\*/", "", read("style.css"), flags=re.S)).strip()
    assert css.count("{") == css.count("}"), "style.css: a block is not closed"
    # From the keys and the script of the language: what app.js looks its texts up in.
    names = json.dumps(keys, ensure_ascii=False, separators=(",", ":"))
    assert "</" not in names
    js = "if(window.WMM_T)window.WMM_WORDS=" + names + ".reduce(function(o,k,i){o[k]=WMM_T[i];return o},{});\n"
    js += "\n".join(s for s in (line.strip() for line in read("app.js").splitlines()) if s and not s.startswith("//"))
    html = re.sub(r"<!--.*?-->", "", read("index.html"), flags=re.S)
    for mark, text in (("%CSS%", css), ("%ICONS%", icons()), ("%LOGO%", logo()), ("%FAVICON%", favicon()), ("%JS%", js)):
        assert mark in html or mark == "%LOGO%", mark
        html = html.replace(mark, text)
    html = re.sub(r"\n\s*", "\n", html)
    # Names and messages come from strangers over the radio. Should one ever get into the page as code, the
    # browser runs only the page's own script, and nothing goes out except to the device and the map server.
    code = html[html.rindex("<script>") + 8:html.rindex("</script>")]
    digest = base64.b64encode(hashlib.sha256(code.encode("utf-8")).digest()).decode()
    assert html.count("%HASH%") == 1
    return html.replace("%HASH%", "sha256-" + digest)


def texts():
    """Every Polish text a person can see: the page's and, from the C files, the device's."""
    js = (SRC / "app.js").read_text(encoding="utf-8")
    out = re.findall(r'\bT\("((?:[^"\\\n]|\\.)+)"', js) + re.findall(r'"([^"\n|]+(?:\|[^"\n|]+){2})"\)', js)
    out += re.findall(r"data-t>([^<]+)<", (SRC / "index.html").read_text(encoding="utf-8"))
    device = json.loads((SRC / "lang" / "device.json").read_text(encoding="utf-8"))
    for f in sorted((ROOT / "firmware" / "main").glob("*.c")) + sorted((ROOT / "firmware" / "components" / "mesh").glob("mesh_*.c")):
        for line in f.read_text(encoding="utf-8").splitlines():
            for x in re.findall(r'"((?:[^"\\]|\\.)*)"', "" if "ESP_LOG" in line else line.split("//")[0]):
                assert not re.search("[ąćęłńóśźżĄĆĘŁŃÓŚŹŻ]", x) or x in device, f"{f.name}: not in lang/device.json: {x}"
    return list(dict.fromkeys(json.loads(f'"{x}"') for x in out + device))


def words(lang, keys):
    if lang == "pl":
        return 'window.WMM_LANG="pl";'
    d = json.loads((SRC / "lang" / f"{lang}.json").read_text(encoding="utf-8"))
    bad = [k for k in keys if k not in d] + [k for k in d if k not in keys]
    bad += [k for k in keys if k in d and sorted(re.findall(r"\{\d\}", k)) != sorted(re.findall(r"\{\d\}", d[k]))]
    bad += [k for k in keys if k in d and "|" in k and d[k].count("|") != (2 if lang == "ru" else 1)]
    assert not bad, f"lang/{lang}.json: {len(bad)} texts: {bad[:8]}"
    return f'window.WMM_LANG="{lang}";window.WMM_T=' + json.dumps([d[k] for k in keys], ensure_ascii=False, separators=(",", ":")) + ";"


def pack(name, data):
    buf = io.BytesIO()
    with gzip.GzipFile(fileobj=buf, mode="wb", compresslevel=9, mtime=0) as z:
        z.write(data)
    (OUT / f"{name}.gz").write_bytes(buf.getvalue())
    return len(buf.getvalue())


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--html")
    p.add_argument("--missing")
    a = p.parse_args()
    keys = texts()
    if a.missing:
        f = SRC / "lang" / f"{a.missing}.json"
        have = json.loads(f.read_text(encoding="utf-8")) if f.exists() else {}
        print("\n".join(k for k in keys if k not in have))
        return
    page = build(keys).encode("utf-8")
    if a.html:
        Path(a.html).write_bytes(page)
    size = pack("index.html", page)
    made = {x: pack(f"{x}.js", words(x, keys).encode("utf-8")) for x in ("pl", *LANGS)}
    print(f"page {len(page)} bytes, gzip {size}; {len(keys)} texts, languages {sum(made.values())}: {made}")


if __name__ == "__main__":
    main()
