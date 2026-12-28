#!/usr/bin/env python3
"""Builds the published site: python3 scripts/build_site.py <output folder>

The pages in site/ are written in Portuguese, with the English of each text in data-en attributes. Search engines
only read what a URL serves, so each page is published twice: in Portuguese, and in English under en/. Canonical and
language links, structured data and sitemap.xml are added here, so they are never written by hand.
"""
import html
import json
import re
import shutil
import sys
from html.parser import HTMLParser
from pathlib import Path

URL = "https://dorayakito.github.io/utau-floss/"
SITE = Path(__file__).resolve().parent.parent / "site"
VOID = {"area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "source", "track", "wbr"}
# data-en-X translates the attribute X; a bare data-en translates what is inside the element.
TRANSLATED = {"data-en-alt": "alt", "data-en-src": "src", "data-en-content": "content"}
LABELS = {
    "Assuntos": "Contents",
    "Gráfico": "Chart",
    "Gráfico de pizza das linhas": "Pie chart of the lines",
    "Buscar arquivo": "Search files",
    "Anterior": "Previous",
    "Próxima": "Next",
    "Capturas": "Screenshots",
    "Método": "Method",
    "Tema claro ou escuro": "Light or dark theme",
    "Duas notas com envelopes, preutterance, overlap e fonemas": "Two notes with envelopes, preutterance, overlap and phonemes",
}


class Translator(HTMLParser):
    """Collects the edits (start, end, new text) that turn a page into its English version."""

    def __init__(self, source):
        super().__init__(convert_charrefs=False)
        self.source = source
        self.lines = [0] + [i + 1 for i, c in enumerate(source) if c == "\n"]
        self.edits = []
        self.open = None  # [tag, depth, inner start, English] of the element being replaced
        self.feed(source)
        self.close()
        assert self.open is None, "data-en element never closed"

    def position(self):
        line, column = self.getpos()
        return self.lines[line - 1] + column

    def handle_starttag(self, tag, attrs):
        if self.open:  # replaced together with its parent
            if tag == self.open[0] and tag not in VOID:
                self.open[1] += 1
            return
        attrs = dict(attrs)
        start, raw = self.position(), self.get_starttag_text()
        new = raw
        for data, name in TRANSLATED.items():
            if data in attrs:
                value = html.escape(attrs[data])
                new = re.sub(rf'(\s{name}=")[^"]*(")', lambda m: m[1] + value + m[2], new)
                new = re.sub(rf'\s{data}="[^"]*"', "", new)
        new = re.sub(r'(\saria-label=")([^"]*)(")', lambda m: m[1] + LABELS.get(m[2], m[2]) + m[3], new)
        new = re.sub(r'\sdata-en="[^"]*"', "", new)
        if new != raw:
            self.edits.append((start, start + len(raw), new))
        if "data-en" in attrs:
            self.open = [tag, 1, start + len(raw), attrs["data-en"]]

    def handle_endtag(self, tag):
        if self.open and tag == self.open[0]:
            self.open[1] -= 1
            if self.open[1] == 0:
                self.edits.append((self.open[2], self.position(), self.open[3]))
                self.open = None


def english(source):
    out, last = [], 0
    for start, end, new in sorted(Translator(source).edits):
        out += [source[last:start], new]
        last = end
    page = "".join(out) + source[last:]
    page = page.replace('<html lang="pt-BR">', '<html lang="en">', 1)
    page = page.replace('content="pt_BR"', 'content="en_US"', 1)
    # en/ is one folder down: everything that is not a page is shared with the Portuguese site.
    return re.sub(r'(\s(?:src|href|srcset)=")(img/|[\w-]+\.(?:js|css)")', r"\1../\2", page)


def address(name, en):
    return URL + ("en/" if en else "") + ("" if name == "index.html" else name)


def structured_data(page, en):
    """What a search engine shows about the program. Version and files come from the download section."""
    downloads = re.findall(r'href="(https://github\.com/[^"]+/releases/download/v([^/"]+)/[^"]+)"', page)
    description = re.search(r'<meta name="description" content="([^"]*)"', page)[1]
    website = {
        "@type": "WebSite",
        "name": "UTAU FLOSS",
        "alternateName": ["utau-floss"],
        "url": URL,
        "inLanguage": ["pt-BR", "en"],
    }
    program = {
        "@type": "SoftwareApplication",
        "name": "UTAU FLOSS",
        "alternateName": ["utau-floss"],
        "description": html.unescape(description),
        "url": address("index.html", en),
        "image": URL + "img/preview.png",
        "applicationCategory": "MultimediaApplication",
        "operatingSystem": "Windows, macOS, Linux, Android",
        "softwareVersion": downloads[0][1],
        "downloadUrl": "https://github.com/dorayakito/utau-floss/releases",
        "license": "https://www.gnu.org/licenses/gpl-3.0.html",
        "isAccessibleForFree": True,
        "offers": {"@type": "Offer", "price": "0", "priceCurrency": "USD"},
        "sameAs": ["https://github.com/dorayakito/utau-floss", "https://vocalsynth.fandom.com/wiki/UTAU_FLOSS"],
    }
    data = {"@context": "https://schema.org", "@graph": [website, program]}
    text = json.dumps(data, ensure_ascii=False).replace("<", "\\u003c")
    return f'<script type="application/ld+json">{text}</script>'


def publish(source, name, en):
    page = english(source) if en else source
    head = [
        f'<link rel="canonical" href="{address(name, en)}">',
        f'<link rel="alternate" hreflang="pt-BR" href="{address(name, False)}">',
        f'<link rel="alternate" hreflang="en" href="{address(name, True)}">',
        f'<link rel="alternate" hreflang="x-default" href="{address(name, True)}">',
        f'<meta property="og:locale:alternate" content="{"pt_BR" if en else "en_US"}">',
    ]
    if name == "index.html":
        head.append(structured_data(page, en))
    page = page.replace("</head>", "".join(f"  {line}\n" for line in head) + "</head>", 1)
    page = re.sub(r'(<meta property="og:url" content=")[^"]*', rf"\g<1>{address(name, en)}", page)
    # On the published site the language button goes to the other URL (pagina.js).
    other = f"../{name}" if en else f"en/{name}"
    button = f'id="idioma" data-outra="{other}" lang="{"pt-BR" if en else "en"}" ' \
             f'aria-label="{"Mudar para português" if en else "Switch to English"}">{"PT" if en else "EN"}<'
    page, found = re.subn(r'id="idioma" lang="en" aria-label="Switch to English">EN<', button, page)
    assert found == 1, f"{name}: language button not found"
    return page


def sitemap(names):
    entries = []
    for name in names:
        links = "".join(f'<xhtml:link rel="alternate" hreflang="{lang}" href="{address(name, en)}"/>'
                        for lang, en in (("pt-BR", False), ("en", True)))
        entries += [f"  <url><loc>{address(name, en)}</loc>{links}</url>" for en in (False, True)]
    return ('<?xml version="1.0" encoding="UTF-8"?>\n'
            '<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9" xmlns:xhtml="http://www.w3.org/1999/xhtml">\n'
            + "\n".join(entries) + "\n</urlset>\n")


def main(out):
    shutil.copytree(SITE, out, dirs_exist_ok=True)
    (out / "en").mkdir(exist_ok=True)
    pages = sorted(SITE.glob("*.html"), key=lambda p: (p.name != "index.html", p.name))
    # Search engine verification files are plain .html files without a <head>: published as they are.
    pages = [p for p in pages if "</head>" in p.read_text(encoding="utf-8")]
    for page in pages:
        source = page.read_text(encoding="utf-8")
        (out / page.name).write_text(publish(source, page.name, False), encoding="utf-8")
        (out / "en" / page.name).write_text(publish(source, page.name, True), encoding="utf-8")
    (out / "sitemap.xml").write_text(sitemap([p.name for p in pages]), encoding="utf-8")


if __name__ == "__main__":
    main(Path(sys.argv[1]))
