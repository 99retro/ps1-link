"""The web interface as it is served: web/index.html with the languages of web/lang/ put in."""
import json
import os


def page(root):
    html = open(os.path.join(root, "web", "index.html"), encoding="utf-8").read()
    folder = os.path.join(root, "web", "lang")
    langs = {name[:-5]: json.load(open(os.path.join(folder, name), encoding="utf-8"))
             for name in sorted(os.listdir(folder)) if name.endswith(".json")}
    mark = "/*LANGS*/{}"
    assert html.count(mark) == 1, "web/index.html must have one /*LANGS*/{} for the languages"
    return html.replace(mark, json.dumps(langs, ensure_ascii=False, separators=(",", ":")))
