"""Serves web/index.html with a fake API, to look at the interface without the hardware.

    python3 tools/dev_server.py [port]     then open http://localhost:8765
"""
import http.server
import json
import os
import sys
import urllib.parse

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "web")
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts"))
import ui_page  # noqa: E402
STATE = {"selected": {"name": "Card1", "channel": 1}}
CARDS = [{"name": "Card1", "channels": [1, 2]}, {"name": "Card2", "channels": [1]}, {"name": "Card3", "channels": [1]},
         {"name": "BOOT", "channels": [1]}, {"name": "SLUS-00594", "channels": [1]}, {"name": "SCUS-94900", "channels": [1, 2, 3]}]


class Handler(http.server.BaseHTTPRequestHandler):
    def send(self, body, kind="application/json; charset=utf-8"):
        data = body if isinstance(body, bytes) else json.dumps(body).encode()
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        path = urllib.parse.urlparse(self.path).path
        if path == "/":
            return self.send(ui_page.page(os.path.join(ROOT, "..")).encode("utf-8"), "text/html; charset=utf-8")
        if path == "/api/status":
            return self.send({"link": "dev", "lang": STATE.get("lang", ""), "console": "on", "uptime": 321, "mqtt": "conectado",
                              "card": {"present": True, "version": "1.5.2", "variant": "SD2PSX", "mode": "PS1", "link": True}, "reset": "ligado", "heap": 180, "heap_min": 99,
                              "selected": STATE["selected"], "wifi": {"ssid": "Casa", "ip": "192.168.1.50", "rssi": -52}})
        if path == "/api/live":
            badge = "https://media.retroachievements.org/Badge/"
            return self.send({"phase": "following", "state": "following", "user": "jogador", "playing": True,
                              "game": {"id": 11240, "title": "Castlevania: Symphony of the Night", "icon": badge + "250352.png", "unlocked": 2, "total": 105,
                                       "points": 10, "presence": "Alucard, nível 3, Entrada"},
                              "disc": {"file": "SLUS_000.67", "hash": "0" * 32},
                              "unlock": {"count": 1, "title": "The Die Is Cast", "text": "Defeat Slogra and Gaibon", "points": 5, "badge": badge + "250353.png"},
                              "link": {"frames": 5400, "whole": 5321, "judged": 5300, "abandoned": 21, "gaps": 0, "resets": 0, "watched": 412, "full": False, "dropped": 0}})
        if path == "/api/history":
            now = int(__import__("time").time())
            return self.send([
                {"started": now - 600, "minutes": 10, "status": 3, "id": 11240, "title": "Castlevania: Symphony of the Night", "file": "SLUS_000.67",
                 "before": 2, "after": 3, "total": 105, "unlocks": 1, "popups": 1, "agent": True, "full": False, "no_popup": False, "open": True},
                {"started": now - 90000, "minutes": 42, "status": 1, "id": 0, "title": "", "file": "SLUS_999.99",
                 "before": 0, "after": 0, "total": 0, "unlocks": 0, "popups": 0, "agent": True, "full": False, "no_popup": False, "open": False},
                {"started": 0, "minutes": 0, "status": 0, "id": 0, "title": "", "file": "SCUS_943.00",
                 "before": 0, "after": 0, "total": 0, "unlocks": 0, "popups": 0, "agent": False, "full": False, "no_popup": False, "open": False}])
        if path == "/api/other":
            return self.send({"ok": True, "slot": "app0", "built": "Dec  4 2026 22:10:03"})
        if path == "/api/ra":
            return self.send({"ok": True, "linked": True, "user": "jogador", "hardcore": 10, "softcore": 296})
        if path == "/api/ra/games":
            return self.send({"Success": True, "Response": {"11240": "Castlevania: Symphony of the Night", "11279": "Crash Bandicoot", "11242": "Final Fantasy VII", "11255": "Metal Gear Solid", "11247": "Castlevania Chronicles"}})
        if path == "/api/ra/game":
            badge = "https://media.retroachievements.org/Badge/"
            return self.send({"Success": True, "PatchData": {"ID": 11240, "Title": "Castlevania: Symphony of the Night", "Achievements": [
                {"ID": 101000001, "Title": "Warning: Unknown Emulator", "Description": "x", "Points": 0, "Flags": 3, "BadgeURL": "", "BadgeLockedURL": ""},
                {"ID": 82635, "Title": "Dracula X", "Description": "Finish the prologue", "Points": 5, "Flags": 3, "BadgeURL": badge + "250352.png", "BadgeLockedURL": badge + "250352_lock.png"},
                {"ID": 82636, "Title": "The Die Is Cast", "Description": "Defeat Slogra and Gaibon", "Points": 5, "Flags": 3, "BadgeURL": badge + "250353.png", "BadgeLockedURL": badge + "250353_lock.png"},
                {"ID": 82637, "Title": "Unofficial", "Description": "not core", "Points": 5, "Flags": 5, "BadgeURL": "", "BadgeLockedURL": ""}]}})
        if path == "/api/ra/unlocks":
            return self.send({"Success": True, "UserUnlocks": [82635, 101000001]})
        if path == "/api/cards":
            return self.send({"ok": True, "fresh": True, "cards": CARDS})
        self.send_error(404)

    def do_POST(self):
        form = urllib.parse.parse_qs(self.rfile.read(int(self.headers.get("Content-Length", 0))).decode())
        if self.path == "/api/lang":
            STATE["lang"] = form.get("lang", [""])[0]
            return self.send({"ok": True})
        if self.path == "/api/card":
            STATE["selected"] = {"name": form["name"][0], "channel": int(form["channel"][0])}
        self.send({"ok": True})

    def log_message(self, *args):
        pass


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8765
    http.server.ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()
