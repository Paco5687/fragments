#!/usr/bin/env python3
"""Make the listening page, docs/index.html, from README.md (no dependencies).

  tools/listen_page.py            # writes docs/index.html
  tools/listen_page.py --check    # exit 1 if docs/index.html is out of date

GitHub shows README.md without its audio players, so the same sounds get a
page of their own, served by GitHub Pages from the docs/ folder.  Nothing is
written twice: the texts, the sound list and the engine list are read from the
README's "Listen" and "The sixteen engines" sections, and the media are the
files scripts/readme-media.sh made in docs/media/.  Run this again whenever
those sections or files change.  It stops with a message if the README no
longer has the shape it expects.
"""
import os
import re
import struct
import sys

REPO_URL = "https://github.com/Paco5687/fragments"
SITE_URL = "https://paco5687.github.io/fragments/"

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "docs", "index.html")


def die(msg):
    sys.exit("listen_page: " + msg + " (has README.md changed shape?)")


def esc(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace('"', "&quot;")


def link(url):
    """A link in the README, as it must read on the page."""
    if re.match(r"^[a-z]+:", url):
        return url
    if url.startswith("#"):
        return REPO_URL + url
    if url.startswith("docs/media/"):
        return url[len("docs/"):]
    return REPO_URL + ("/tree/main/" if url.endswith("/") else "/blob/main/") + url


def inline(md):
    """The little Markdown the README's prose uses: code, links, bold, italics."""
    codes = []

    def keep(m):
        codes.append("<code>" + esc(m.group(1)) + "</code>")
        return "\0%d\0" % (len(codes) - 1)

    s = re.sub(r"`([^`]+)`", keep, md)
    s = esc(s)
    s = re.sub(r"\[([^\]]+)\]\(([^)\s]+)\)", lambda m: '<a href="%s">%s</a>' % (link(m.group(2)), m.group(1)), s)
    s = re.sub(r"\*\*([^*]+)\*\*", r"<strong>\1</strong>", s)
    s = re.sub(r"\*([^*]+)\*", r"<em>\1</em>", s)
    return re.sub("\0(\\d+)\0", lambda m: codes[int(m.group(1))], s)


def blocks(md):
    """Split prose into ('p', text) and ('ul', [items]); raw HTML blocks are skipped."""
    out = []
    for chunk in re.split(r"\n\s*\n", md.strip()):
        chunk = chunk.strip("\n")
        if not chunk or chunk.lstrip().startswith("<") or chunk.lstrip().startswith("|"):
            continue
        if chunk.startswith("- "):
            items = re.split(r"\n(?=- )", chunk)
            out.append(("ul", [" ".join(l.strip() for l in i[2:].split("\n")) for i in items]))
        else:
            out.append(("p", " ".join(l.strip() for l in chunk.split("\n"))))
    return out


def html_blocks(bl, indent="      "):
    out = []
    for kind, v in bl:
        if kind == "p":
            out.append("%s<p>%s</p>" % (indent, inline(v)))
        else:
            out.append("%s<ul>\n%s\n%s</ul>" % (indent, "\n".join("%s  <li>%s</li>" % (indent, inline(i)) for i in v), indent))
    return "\n".join(out)


def section(text, heading):
    """The text under a heading, up to the next heading of the same or a higher level."""
    m = re.search(r"^(#+) %s\s*$" % re.escape(heading), text, re.M)
    if not m:
        die("no heading '%s'" % heading)
    rest = text[m.end():]
    n = re.search(r"^#{1,%d} " % len(m.group(1)), rest, re.M)
    return rest[:n.start()] if n else rest


def png_size(rel):
    path = os.path.join(ROOT, "docs", rel)
    if not os.path.exists(path):
        die("docs/%s is missing: run scripts/readme-media.sh" % rel)
    with open(path, "rb") as f:
        head = f.read(24)
    return struct.unpack(">II", head[16:24])


def media(url):
    if not url.startswith("docs/media/"):
        die("unexpected media path " + url)
    return url[len("docs/"):]


def sounds(md):
    """The rows of a sample table: one dict per sound."""
    out = []
    for row in re.findall(r"<tr>(.*?)</tr>", md, re.S):
        cells = re.findall(r"<td>(.*?)</td>", row, re.S)
        if len(cells) != 2:
            die("a sample row without two cells")
        parts = [p.strip() for p in cells[0].split("<br>")]
        title = re.match(r"<b>(.*)</b>$", parts[0])
        audio = [i for i, p in enumerate(parts) if p.startswith("<audio")]
        img = re.search(r'<img src="([^"]+)"[^>]*alt="([^"]*)"', cells[1])
        if not title or len(audio) != 1 or not img:
            die("a sample row I cannot read: " + parts[0])
        a = audio[0]
        src = re.search(r'src="([^"]+)"', parts[a]).group(1)
        secs = re.search(r"\(([\d.]+)&nbsp;s\)", parts[a + 1])
        if not secs or a < 2:
            die("no length or no details for " + parts[0])
        num, _, name = title.group(1).partition("&nbsp;")
        if not name:
            num, name = "", title.group(1)
        mp3 = media(src)[:-4] + ".mp3"
        out.append({
            "num": num.strip(), "name": name.strip(), "meta": parts[1],
            "desc": parts[2] if a > 2 else "", "ogg": media(src),
            "mp3": mp3 if os.path.exists(os.path.join(ROOT, "docs", mp3)) else "",
            "secs": secs.group(1), "img": media(img.group(1)), "alt": img.group(2),
        })
    return out


def sound_card(s):
    w, h = png_size(s["img"])
    label = ("%s %s" % (s["num"], s["name"])).strip()
    sources = '<source src="%s" type=\'audio/ogg; codecs="vorbis"\'>' % s["ogg"]
    files = '<a href="%s" download>Ogg Vorbis</a>' % s["ogg"]
    if s["mp3"]:
        sources += '<source src="%s" type="audio/mpeg">' % s["mp3"]
        files += ' &middot; <a href="%s" download>MP3</a>' % s["mp3"]
    lines = [
        '      <article class="sound">',
        '        <h4>%s%s</h4>' % ('<span class="num">%s</span> ' % s["num"].zfill(2) if s["num"] else "", s["name"]),
        '        <p class="meta">%s</p>' % s["meta"],
        '        <div class="spec" data-seconds="%s" data-name="%s"><img src="%s" width="%d" height="%d" alt="%s" loading="lazy" decoding="async"><span class="playhead" hidden></span></div>'
        % (s["secs"], esc(label), s["img"], w, h, s["alt"]),
        '        <audio controls preload="none">%s</audio>' % sources,
        ('        <p class="desc">%s</p>' % s["desc"]) if s["desc"] else None,
        '        <p class="files">%s&nbsp;s &middot; %s</p>' % (s["secs"], files),
        '      </article>',
    ]
    return "\n".join(l for l in lines if l is not None)


def engines(md):
    pics = re.findall(r'<td><img src="([^"]+)"[^>]*alt="([^"]*)"><br><b>([^<]+)</b>', md)
    rows = re.findall(r"^\| (\d+) \| \*\*([A-Z]+)\*\* — ([^|]+?) \| ([^|]+?) \| (.+?) \|$", md, re.M)
    if len(pics) != 16 or len(rows) != 16:
        die("expected 16 engine pictures and 16 engine rows, found %d and %d" % (len(pics), len(rows)))
    out = []
    for (src, alt, pic_name), (num, name, tag, controls, what) in zip(pics, rows):
        if pic_name != name:
            die("engine picture %s does not match row %s" % (pic_name, name))
        out.append({"num": num, "name": name, "tag": tag, "controls": controls, "what": what,
                    "img": media(src), "alt": alt})
    return out


def engine_card(e):
    w, h = png_size(e["img"])
    return "\n".join([
        '      <article class="engine">',
        '        <img src="%s" width="%d" height="%d" alt="%s" loading="lazy" decoding="async">' % (e["img"], w, h, e["alt"]),
        '        <h3><span class="num">%s</span> %s <span class="tag">%s</span></h3>' % (e["num"].zfill(2), e["name"], esc(e["tag"])),
        '        <p class="meta">%s</p>' % " &middot; ".join("<code>%s</code>" % esc(c.strip()) for c in e["controls"].split(",")),
        '        <p class="desc">%s</p>' % inline(e["what"]),
        '      </article>',
    ])


CSS = """
:root {
  /* the instrument's own palette (src/gfx/draw.h); text-dim is lightened for small print */
  --bg: #0a0906; --panel: #15120c; --grid: #2a2416; --grid-hi: #4a3c1c;
  --amber: #ffb000; --amber-dim: #8a6000; --green: #9bd35a; --text: #f2e6c8; --text-dim: #a3977c;
  --mono: ui-monospace, "SF Mono", Menlo, Consolas, "DejaVu Sans Mono", "Liberation Mono", monospace;
  --sans: system-ui, -apple-system, "Segoe UI", Roboto, "Helvetica Neue", Arial, sans-serif;
  color-scheme: dark;
}
* { box-sizing: border-box; }
html { -webkit-text-size-adjust: 100%; scroll-behavior: smooth; }
body { margin: 0; background: var(--bg); color: var(--text); font: 16px/1.55 var(--sans); }
.wrap { max-width: 1120px; margin: 0 auto; padding: 0 16px; }
a { color: var(--green); text-underline-offset: 2px; }
a:hover { color: var(--amber); }
:focus-visible { outline: 2px solid var(--green); outline-offset: 2px; }
code { font: 0.9em var(--mono); color: var(--amber); overflow-wrap: anywhere; }
img { max-width: 100%; height: auto; display: block; }

.bar { border-bottom: 1px solid var(--grid-hi); background: var(--panel); }
.bar .wrap { display: flex; flex-wrap: wrap; align-items: center; gap: 4px 20px; padding-top: 8px; padding-bottom: 8px; }
.bar .mark { font: 700 1.05rem var(--mono); letter-spacing: 0.12em; color: var(--amber); text-decoration: none; margin-right: auto; }
.bar nav { display: flex; flex-wrap: wrap; gap: 4px 18px; }
.bar nav a { font: 0.8rem var(--mono); letter-spacing: 0.06em; text-transform: uppercase; color: var(--text-dim); text-decoration: none; padding: 4px 0; }
.bar nav a:hover { color: var(--amber); }

.hero { display: grid; gap: 28px; align-items: center; padding: 36px 0 12px; }
@media (min-width: 880px) { .hero { grid-template-columns: 5fr 6fr; } }
h1 { font: 700 clamp(2.2rem, 7vw, 3.4rem)/1 var(--mono); letter-spacing: 0.1em; color: var(--amber); margin: 0 0 12px; }
.tagline { font: 0.95rem var(--mono); color: var(--green); margin: 0 0 18px; }
.lede { margin: 0 0 22px; max-width: 62ch; }
.hero img { border: 1px solid var(--grid-hi); }
.buttons { display: flex; flex-wrap: wrap; gap: 10px; }
.button { font: 0.85rem var(--mono); letter-spacing: 0.06em; text-transform: uppercase; text-decoration: none;
  color: var(--amber); border: 1px solid var(--amber-dim); padding: 9px 14px; }
.button:hover { border-color: var(--amber); }
.button.main { background: var(--amber); border-color: var(--amber); color: var(--bg); }
.button.main:hover { color: var(--bg); background: #ffc440; }

section { padding: 34px 0 6px; }
h2 { font: 700 1.05rem var(--mono); letter-spacing: 0.14em; text-transform: uppercase; color: var(--amber);
  margin: 0 0 16px; padding-bottom: 8px; border-bottom: 1px solid var(--grid-hi); }
h3.group { font: 700 0.95rem var(--mono); letter-spacing: 0.08em; text-transform: uppercase; color: var(--text); margin: 30px 0 4px; }
.prose { max-width: 76ch; }
.prose p, .prose ul { margin: 0 0 12px; }
.prose ul { padding-left: 20px; }
.prose li { margin-bottom: 6px; }
.note { color: var(--text-dim); font-size: 0.93rem; }
.hint { display: none; color: var(--text-dim); font-size: 0.93rem; margin: 0 0 4px; }
.js .hint { display: block; }
.no-audio-note { display: none; border: 1px solid var(--amber-dim); padding: 10px 14px; margin: 0 0 14px; }
.no-audio .no-audio-note { display: block; }

.cards { display: grid; grid-template-columns: repeat(auto-fill, minmax(min(100%, 320px), 1fr)); gap: 16px; margin: 14px 0 0; }
article { background: var(--panel); border: 1px solid var(--grid-hi); padding: 14px; display: flex; flex-direction: column; gap: 9px; min-width: 0; }
article.playing { border-color: var(--amber); }
article h3, article h4 { font: 700 1rem var(--mono); letter-spacing: 0.06em; margin: 0; color: var(--text); }
.num { color: var(--amber-dim); }
.tag { display: block; font-weight: 400; font-size: 0.78rem; color: var(--green); margin-top: 3px; }
article p { margin: 0; }
.meta { font: 0.8rem var(--mono); color: var(--text-dim); }
.desc { font-size: 0.93rem; }
.files { font: 0.78rem var(--mono); color: var(--text-dim); margin-top: auto; }
.spec { position: relative; border: 1px solid var(--grid); background: var(--bg); overflow: hidden; }
.js .spec { cursor: pointer; }
.spec img { width: 100%; }
.playhead { position: absolute; top: 0; bottom: 0; width: 2px; margin-left: -1px; background: var(--text); pointer-events: none; }
audio { width: 100%; height: 40px; }
.engines { grid-template-columns: repeat(auto-fill, minmax(min(100%, 250px), 1fr)); }
.engine img { border: 1px solid var(--grid); }
.two { display: grid; gap: 8px 40px; }
@media (min-width: 880px) { .two { grid-template-columns: 1fr 1fr; } }
.two h3 { font: 700 0.95rem var(--mono); letter-spacing: 0.08em; text-transform: uppercase; margin: 0 0 10px; }

footer { margin-top: 44px; border-top: 1px solid var(--grid-hi); padding: 18px 0 40px; color: var(--text-dim); font-size: 0.88rem; }
footer p { margin: 0 0 6px; }
@media (prefers-reduced-motion: reduce) { html { scroll-behavior: auto; } }
"""

# Plain ES5, so that old browsers get the players even if not the extras.
JS = """
(function () {
  var audios = Array.prototype.slice.call(document.querySelectorAll('article.sound audio'));
  var probe = document.createElement('audio');
  if (!probe.canPlayType || (!probe.canPlayType('audio/ogg; codecs="vorbis"') && !probe.canPlayType('audio/mpeg'))) {
    document.documentElement.className += ' no-audio';
  }
  function start(a) { var p = a.play(); if (p && p['catch']) p['catch'](function () {}); }
  audios.forEach(function (a) {
    var card = a.parentNode, spec = card.querySelector('.spec'), head = card.querySelector('.playhead');
    var secs = parseFloat(spec.getAttribute('data-seconds')), raf = 0;
    function length() { return isFinite(a.duration) && a.duration > 0 ? a.duration : secs; }
    function draw() { head.style.left = 100 * Math.min(1, a.currentTime / length()) + '%'; head.hidden = false; }
    function loop() { draw(); raf = window.requestAnimationFrame(loop); }
    function stop() { window.cancelAnimationFrame(raf); draw(); card.className = card.className.replace(' playing', ''); }
    a.addEventListener('play', function () {
      audios.forEach(function (o) { if (o !== a) o.pause(); });
      window.cancelAnimationFrame(raf);
      if (card.className.indexOf(' playing') < 0) card.className += ' playing';
      loop();
    });
    a.addEventListener('pause', stop);
    a.addEventListener('ended', stop);
    a.addEventListener('seeked', draw);
    spec.setAttribute('role', 'button');
    spec.setAttribute('tabindex', '0');
    spec.setAttribute('aria-label', 'Play ' + spec.getAttribute('data-name') + '. A click on the picture plays from that point.');
    spec.addEventListener('click', function (e) {
      var r = spec.getBoundingClientRect();
      var at = Math.max(0, Math.min(1, (e.clientX - r.left) / r.width));
      function go() { try { a.currentTime = at * length(); } catch (err) {} }
      if (a.readyState >= 1) go(); else a.addEventListener('loadedmetadata', function once() { a.removeEventListener('loadedmetadata', once); go(); });
      start(a);
    });
    spec.addEventListener('keydown', function (e) {
      if (e.key === ' ' || e.key === 'Spacebar' || e.key === 'Enter') { e.preventDefault(); if (a.paused) start(a); else a.pause(); }
    });
  });
})();
"""


def build():
    readme = open(os.path.join(ROOT, "README.md"), encoding="utf-8").read()
    top = readme.split("\n## ", 1)[0]
    # the paragraphs of the opening, without its line of links ("**[Listen ...")
    lead = [v for k, v in blocks(top.split("\n", 1)[1]) if k == "p" and not v.startswith("**[")]
    if len(lead) != 3 or "*Discover." not in lead[0]:
        die("the opening is not a description with its tagline and two paragraphs")
    described, tagline = lead[0].split(" *", 1)
    tagline = tagline.rstrip("*")
    hero = re.search(r'^<img src="([^"]+)"[^>]*alt="([^"]*)"', top, re.M)
    if not hero:
        die("no picture at the top")

    listen = section(readme, "Listen")
    groups = []
    for title, anchor in (("The first eight", "first-eight"), ("The strange module, first batch", "module-1"),
                          ("The strange module, second batch", "module-2"), ("A GENERATE phrase", "generate")):
        md = section(listen, title)
        groups.append((title, anchor, blocks(md), sounds(md)))
    counts = [len(g[3]) for g in groups]
    if counts != [8, 8, 8, 1]:
        die("expected 8 + 8 + 8 sounds and one take, found %s" % counts)
    made = blocks(section(listen, "How the samples were made"))
    reading = blocks(section(listen, "Reading the spectrograms"))[:2]   # not the note on viewers without players

    eng_md = section(readme, "The sixteen engines")
    eng = engines(eng_md)
    eng_text = [b for b in blocks(eng_md) if b[0] == "p"]
    if len(eng_text) < 2:
        die("the engines section has lost its paragraphs")

    made_with = open(os.path.join(ROOT, "docs", "media", "made-with.txt"), encoding="utf-8").read().strip()
    guide = os.path.exists(os.path.join(ROOT, "docs", "INSTALL.md"))
    hw, hh = png_size(media(hero.group(1)))
    title = "FRAGMENTS — an instrument for the PocketCHIP"

    p = []
    p.append("""<!doctype html>
<html lang="en-GB">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="color-scheme" content="dark">
<title>%s</title>
<meta name="description" content="%s Listen to its 24 factory sounds and see its sixteen sound engines.">
<meta property="og:type" content="website">
<meta property="og:title" content="%s">
<meta property="og:description" content="%s">
<meta property="og:url" content="%s">
<meta property="og:image" content="%s%s">
<link rel="icon" href="data:image/svg+xml,%%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 16 16'%%3E%%3Crect width='16' height='16' fill='%%230a0906'/%%3E%%3Crect x='3' y='3' width='10' height='10' fill='none' stroke='%%23ffb000' stroke-width='2'/%%3E%%3C/svg%%3E">
<!-- Made by tools/listen_page.py from README.md: edit those, not this file. -->
<style>%s</style>
<script>document.documentElement.className = 'js';</script>
</head>
<body>
<header class="bar">
  <div class="wrap">
    <a class="mark" href="#top">FRAGMENTS</a>
    <nav aria-label="On this page">
      <a href="#listen">Listen</a>
      <a href="#engines">Engines</a>
      <a href="#samples">About the samples</a>%s
      <a href="%s">GitHub</a>
    </nav>
  </div>
</header>
<main class="wrap" id="top">
  <div class="hero">
    <div>
      <h1>FRAGMENTS</h1>
      <p class="tagline">%s</p>
      <p class="lede">%s</p>
      <div class="buttons">
        <a class="button main" href="#listen">Listen</a>%s
        <a class="button" href="%s#readme">Read more</a>
      </div>
    </div>
    <img src="%s" width="%d" height="%d" alt="%s">
  </div>
""" % (esc(title), esc(described), esc(title), esc(described), SITE_URL, SITE_URL, media(hero.group(1)), CSS,
       ('\n      <a href="%s/blob/main/docs/INSTALL.md">Install</a>' % REPO_URL) if guide else "",
       REPO_URL, inline(tagline), inline(lead[1]),
       ('\n        <a class="button" href="%s/blob/main/docs/INSTALL.md">Install it</a>' % REPO_URL) if guide else "",
       REPO_URL, media(hero.group(1)), hw, hh, hero.group(2)))

    p.append("""  <section id="listen">
    <h2>Listen</h2>
    <div class="prose">
      <p class="no-audio-note">This browser cannot play these sounds in the page. The links under each one download the files.</p>
      <p class="note">%s</p>
      <p class="hint">Each picture is the sound drawn out: time runs from left to right, low notes are at the bottom. A click on a picture plays from that point. <a href="#samples">More about the pictures and the samples.</a></p>
    </div>""" % inline(lead[2]))
    for title, anchor, text, items in groups:
        p.append('    <h3 class="group" id="%s">%s</h3>' % (anchor, esc(title)))
        if text:
            p.append('    <div class="prose">\n%s\n    </div>' % html_blocks(text))
        p.append('    <div class="cards">\n%s\n    </div>' % "\n".join(sound_card(s) for s in items))
    p.append("  </section>\n")

    p.append("""  <section id="engines">
    <h2>The sixteen engines</h2>
    <div class="prose">
%s
    </div>
    <div class="cards engines">
%s
    </div>
    <div class="prose">
      <p class="note" style="margin-top:14px">%s</p>
    </div>
  </section>
""" % (html_blocks(eng_text[:1]), "\n".join(engine_card(e) for e in eng), inline(eng_text[1][1])))

    p.append("""  <section id="samples">
    <h2>About the samples</h2>
    <div class="two prose">
      <div>
        <h3>How the samples were made</h3>
%s
      </div>
      <div>
        <h3>Reading the pictures</h3>
%s
      </div>
    </div>
  </section>
</main>
<footer>
  <div class="wrap">
    <p>FRAGMENTS is open source under the <a href="%s/blob/main/LICENSE">MIT licence</a>. Source, manual and the whole story: <a href="%s">%s</a>.</p>
    <p>%s This page is made from the README by <code>tools/listen_page.py</code>.</p>
  </div>
</footer>
<script>%s</script>
</body>
</html>
""" % (html_blocks(made, "        "), html_blocks(reading, "        "), REPO_URL, REPO_URL,
       REPO_URL.split("//", 1)[1], esc(made_with), JS))
    return "\n".join(p)


def main():
    page = build()
    if "--check" in sys.argv[1:]:
        old = open(OUT, encoding="utf-8").read() if os.path.exists(OUT) else ""
        if old != page:
            sys.exit("docs/index.html is out of date: run tools/listen_page.py")
        print("docs/index.html is up to date")
        return
    with open(OUT, "w", encoding="utf-8") as f:
        f.write(page)
    print("wrote docs/index.html (%d bytes): %d sounds, 16 engines" % (len(page.encode("utf-8")), page.count('<article class="sound">')))


if __name__ == "__main__":
    main()
