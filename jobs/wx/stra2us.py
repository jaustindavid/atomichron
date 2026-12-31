"""The little of Stra2us the weather job needs, in standard Python only.

Contract: docs/client_spec.md in the stra2us repository. Every request is
signed over path + body + timestamp (never the query string) and every
reply's signature and age are checked before it is believed.
"""

import hashlib
import hmac
import time
import urllib.error
import urllib.request

MAX_DRIFT_S = 300
TIMEOUT_S = 10


class Stra2usError(Exception):
    pass


def unpack_str(body):
    """Decode a MessagePack str. None for a miss (nil or a "not found" map)."""
    if not body:
        raise Stra2usError("empty reply")
    b = body[0]
    if b == 0xC0 or 0x80 <= b <= 0x8F:
        return None
    if 0xA0 <= b <= 0xBF:
        start, n = 1, b & 0x1F
    elif b == 0xD9:
        start, n = 2, int.from_bytes(body[1:2], "big")
    elif b == 0xDA:
        start, n = 3, int.from_bytes(body[1:3], "big")
    else:
        raise Stra2usError("value is not text")
    if len(body) != start + n:
        raise Stra2usError("value is cut short")
    try:
        return body[start:].decode("utf-8")
    except UnicodeDecodeError:
        raise Stra2usError("value is not UTF-8") from None


class Client:
    def __init__(self, server, client_id, secret_hex):
        self.server = server.rstrip("/")
        self.client_id = client_id
        self.secret = bytes.fromhex(secret_hex)

    def _sign(self, path, body, ts):
        return hmac.new(self.secret, path.encode() + body + ts.encode(),
                        hashlib.sha256).hexdigest()

    def _call(self, method, path, body=b"", query=""):
        ts = str(int(time.time()))
        headers = {"X-Client-ID": self.client_id, "X-Timestamp": ts,
                   "X-Signature": self._sign(path, body, ts)}
        if method == "POST":
            headers["Content-Type"] = "text/plain"  # the server packs it as str
        req = urllib.request.Request(self.server + path + query, method=method,
                                     data=body if method == "POST" else None,
                                     headers=headers)
        try:
            with urllib.request.urlopen(req, timeout=TIMEOUT_S) as r:
                reply, h = r.read(), r.headers
        except urllib.error.HTTPError as e:
            raise Stra2usError("%s %s: HTTP %d" % (method, path, e.code)) from None
        except OSError as e:
            raise Stra2usError("%s %s: %s" % (method, path, type(e).__name__)) from None
        rts = h.get("X-Response-Timestamp") or ""
        good = self._sign(path, reply, rts)
        if not hmac.compare_digest(good, h.get("X-Response-Signature") or ""):
            raise Stra2usError("%s %s: bad reply signature" % (method, path))
        if not rts.isdigit() or abs(time.time() - int(rts)) > MAX_DRIFT_S:
            raise Stra2usError("%s %s: reply is too old" % (method, path))
        return reply

    def get_text(self, key):
        return unpack_str(self._call("GET", "/kv/" + key))

    def put_text(self, key, text):
        self._call("POST", "/kv/" + key, text.encode("utf-8"))

    def publish(self, topic, text, ttl):
        self._call("POST", "/q/" + topic, text.encode("utf-8"), "?ttl=%d" % ttl)
