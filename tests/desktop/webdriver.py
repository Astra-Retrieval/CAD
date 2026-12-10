"""A minimal W3C WebDriver client (standard library only) for tauri-driver."""
import base64
import json
import urllib.request


class WebDriverError(RuntimeError):
    pass


class Session:
    def __init__(self, base: str, application: str):
        self.base = base
        reply = self._call("POST", "/session", {
            "capabilities": {"alwaysMatch": {"browserName": "wry", "tauri:options": {"application": application}}},
        }, raw=True)
        self.id = reply["sessionId"]

    def _call(self, method, path, body=None, raw=False):
        url = self.base + (path if raw else f"/session/{self.id}{path}")
        data = None if body is None else json.dumps(body).encode()
        request = urllib.request.Request(url, data=data, method=method,
                                         headers={"Content-Type": "application/json"})
        # The driver is on loopback; never route it through a proxy.
        opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        try:
            with opener.open(request, timeout=30) as response:
                return json.loads(response.read())["value"]
        except urllib.error.HTTPError as error:
            raise WebDriverError(error.read().decode(errors="replace")) from None

    def find(self, css: str) -> str:
        element = self._call("POST", "/element", {"using": "css selector", "value": css})
        return next(iter(element.values()))

    def text(self, css: str) -> str:
        """Visible text of the element, or "" while it does not exist yet."""
        try:
            return self._call("GET", f"/element/{self.find(css)}/text")
        except WebDriverError as error:
            if "no such element" in str(error) or "stale element" in str(error):
                return ""
            raise

    def rect(self, css: str) -> dict:
        return self._call("GET", f"/element/{self.find(css)}/rect")

    def screenshot(self) -> bytes:
        return base64.b64decode(self._call("GET", "/screenshot"))

    def script(self, source: str, *args):
        return self._call("POST", "/execute/sync", {"script": source, "args": list(args)})

    def pointer(self, steps):
        """steps: list of ("move", x, y) | ("down", button) | ("up", button) | ("pause", ms)."""
        actions = []
        for step in steps:
            if step[0] == "move":
                actions.append({"type": "pointerMove", "duration": 40, "x": int(step[1]), "y": int(step[2]),
                                "origin": "viewport"})
            elif step[0] == "pause":
                actions.append({"type": "pause", "duration": step[1]})
            else:
                actions.append({"type": "pointerDown" if step[0] == "down" else "pointerUp", "button": step[1]})
        self._call("POST", "/actions", {"actions": [
            {"type": "pointer", "id": "mouse", "parameters": {"pointerType": "mouse"}, "actions": actions}]})
        self._call("DELETE", "/actions")

    def close(self):
        try:
            self._call("DELETE", "")
        except (WebDriverError, OSError):
            pass
