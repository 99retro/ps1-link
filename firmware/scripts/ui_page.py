"""The web interface as it is served: web/index.html with the languages of web/lang/ and the fonts of
web/*.woff2 put in."""
import base64
import json
import os


def page(root):
    html = open(os.path.join(root, "web", "index.html"), encoding="utf-8").read()
    folder = os.path.join(root, "web", "lang")
    langs = {name[:-5]: json.load(open(os.path.join(folder, name), encoding="utf-8"))
             for name in sorted(os.listdir(folder)) if name.endswith(".json")}
    mark = "/*LANGS*/{}"
    assert html.count(mark) == 1, "web/index.html must have one /*LANGS*/{} for the languages"
    for name in sorted(os.listdir(os.path.join(root, "web"))):
        if name.endswith(".woff2"):
            use = "url(fonts/%s)" % name
            assert html.count(use) == 1, "web/index.html must use %s once" % name
            html = html.replace(use, "url(data:font/woff2;base64,%s)" % base64.b64encode(open(os.path.join(root, "web", name), "rb").read()).decode())
    return html.replace(mark, json.dumps(langs, ensure_ascii=False, separators=(",", ":")))
