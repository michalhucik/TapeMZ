"""Vygeneruje příručku GUI z textů vestavěné nápovědy a katalogů gettext."""
import gettext
import html
import json
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
STYLE = """
body {max-width:48rem;margin:auto;padding:2rem;font:1rem/1.6 system-ui,sans-serif;
      background:#111113;color:#eee;overflow-wrap:anywhere}
h1,h2 {color:#ffc167}
nav {display:flex;flex-wrap:wrap;gap:.45rem 1rem;border-block:1px solid #52525b;padding:1rem 0}
a {color:#ffcb84;text-underline-offset:.2em}
h2:target {border-inline-start:.25rem solid #ffc167;padding-inline-start:.5rem}
kbd {font-size:1rem;font-weight:bold}
dt {padding-top:.6rem} dd {margin-left:1rem}
@media screen and (max-width:30rem) {body {padding:1rem} dd {margin-inline-start:.5rem}}
@media print {nav {display:none} body,h1,h2 {background:white;color:black}}
"""


def entries():
    """Načte dvojice řetězců z guide.inc. Neznámý zápis zastaví sestavení."""
    for line in (ROOT / "src/tapemz/guide.inc").read_text(encoding="utf-8").splitlines():
        if line.startswith(("/**", " *")) or not line.strip():
            continue
        row = re.fullmatch(r'\{("(?:[^"\\]|\\.)*"),_\(("(?:[^"\\]|\\.)*")\)\},', line)
        if not row:
            raise ValueError(f"Invalid guide entry: {line}")
        yield tuple(json.loads(field) for field in row.groups())


def generate(build):
    """Vrátí mapu relativních jmen na soubory HTML a Markdown vedle sestavení."""
    files = {}
    content = list(entries())
    sections=[(kind[8:],key) for kind,key in content if kind.startswith("section:")]
    ids=[anchor for anchor,_ in sections]
    if not ids or len(ids)!=len(set(ids)) or any(not re.fullmatch("[a-z]+",anchor) for anchor in ids):
        raise ValueError("Missing, invalid or duplicate manual section")
    if not content:
        raise ValueError("Empty guide")
    languages = sorted(po.parents[1].name for po in (ROOT / "src/locale").glob("*/LC_MESSAGES/tapemz.po"))
    for lang in ["en", *languages]:
        if not re.fullmatch("[a-z]{2}", lang):
            raise ValueError(f"Unexpected manual language: {lang}")
        if lang == "en":
            catalog = gettext.NullTranslations()
        else:
            with (build / "locale" / lang / "LC_MESSAGES/tapemz.mo").open("rb") as stream:
                catalog = gettext.GNUTranslations(stream)

        def translate(key):
            """Vyžádá úplný překlad pro každý řádek příručky."""
            text = catalog.gettext(key)
            if lang != "en" and (not text or key not in catalog._catalog):
                raise ValueError(f"Missing {lang} translation: {key}")
            return text

        title = "TapeMZ! - " + translate("User Manual")
        md = ["# " + title]
        page = [f'<!doctype html><html lang="{lang}"><head><meta charset="utf-8">',
                '<meta name="viewport" content="width=device-width, initial-scale=1">',
                f'<title>{html.escape(title)}</title><style>{STYLE}</style></head>',
                f'<body><main><h1>{html.escape(title)}</h1>']
        page.append("<nav>")
        for anchor,key in sections:
            page.append(f'<a href="#{anchor}">{html.escape(translate(key))}</a>')
        page.append("</nav>")
        for kind, key in content:
            text = translate(key)
            safe = html.escape(text)
            if kind.startswith("section:"):
                page.append(f'<h2 id="{kind[8:]}">{safe}</h2>')
                md.append("## " + text)
            elif kind == "group:":
                page.append(f"<h3>{safe}</h3>")
                md.append("### " + text)
            elif not kind:
                page.append(f"<p>{safe}</p>")
                md.append(text)
            else:
                shortcut = translate(kind) if kind == "Space" else kind
                page.append(f"<dl><dt><kbd>{html.escape(shortcut)}</kbd></dt><dd>{safe}</dd></dl>")
                md.append(f"- `{shortcut}` - {text}")
        page.append("</main></body></html>")
        for suffix, payload in (("md", "\n\n".join(md)), ("html", "\n".join(page))):
            name = f"docs/{'cz' if lang == 'cs' else lang}/guide.{suffix}"
            path = build / name
            path.parent.mkdir(parents=True, exist_ok=True)
            data = (payload + "\n").encode("utf-8")
            if not path.exists() or path.read_bytes() != data:
                path.write_bytes(data)
            files[name] = path
    return files


if __name__ == "__main__":
    generate(Path(sys.argv[1]))
