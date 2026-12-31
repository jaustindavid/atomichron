#include "Stra2us.h"
#include "hmac_sha256.h"

#include <ctype.h>
#include <stdarg.h>
#include <string.h>
#include <strings.h>
#include <time.h>

// The only platform-specific pieces. Both TCP classes share the Arduino
// Client shape (connect / write / available / read / connected / stop),
// so nothing below this block cares which one it has.
#if defined(PLATFORM_ID)    // set by every Particle Device OS build
typedef TCPClient S2Tcp;
static inline long s2Now() { return (long)Time.now(); }
#else
#include <esp_random.h>
typedef WiFiClient S2Tcp;
static inline long s2Now() { return (long)time(nullptr); }
#endif

// One request at a time, always from the application thread, so the
// buffers are static rather than on the stack. Replies here are tiny
// (a few hundred bytes of headers plus a msgpack scalar or a short status
// map); 1 KB is ample. The request buffer bounds the publish body at
// roughly 700 bytes, which is several times a clock's status line.
static uint8_t s_resp[1536];
static char    s_req[1024];

// Server-enforced, and enforced back: a reply whose timestamp is further
// than this from our clock is rejected as a replay.
static const long MAX_SKEW_S = 300;
static const unsigned long REPLY_TIMEOUT_MS = 6000;

static int hexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

Stra2us::Stra2us(const char* host, int port, const char* clientId,
                 const char* secretHex, const char* app, const char* device)
    : host_(host), port_(port), clientId_(clientId), app_(app),
      device_(device), secretOk_(false) {
    err_[0] = '\0';
    // A device header that still holds the placeholder, or a secret pasted
    // with a stray character, must fail loudly here rather than produce
    // signatures the server silently rejects.
    if (secretHex && strlen(secretHex) == 64) {
        secretOk_ = true;
        for (int i = 0; i < 32; i++) {
            int hi = hexNibble(secretHex[i * 2]);
            int lo = hexNibble(secretHex[i * 2 + 1]);
            if (hi < 0 || lo < 0) { secretOk_ = false; break; }
            secret_[i] = (uint8_t)((hi << 4) | lo);
        }
    }
}

void Stra2us::setErr_(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err_, sizeof(err_), fmt, ap);
    va_end(ap);
}

// Signature = hex(HMAC-SHA256(secret, URI || body || timestamp-as-decimal)).
// The same construction is used for requests (our timestamp) and replies
// (the server's X-Response-Timestamp).
void Stra2us::sign_(const char* uri, const uint8_t* body, size_t bodyLen,
                    const char* ts, char outHex[65]) {
    HMAC_SHA256_CTX ctx;
    hmac_sha256_init(&ctx, secret_, 32);
    hmac_sha256_update(&ctx, (const uint8_t*)uri, strlen(uri));
    if (body && bodyLen > 0) hmac_sha256_update(&ctx, body, bodyLen);
    hmac_sha256_update(&ctx, (const uint8_t*)ts, strlen(ts));
    uint8_t mac[32];
    hmac_sha256_final(&ctx, mac);
    for (int i = 0; i < 32; i++) snprintf(&outHex[i * 2], 3, "%02x", mac[i]);
    outHex[64] = '\0';
}

// Finds a header by name (case-insensitive; the server sends lower-case)
// within the header block and copies its value. Returns false if absent.
static bool headerValue(const char* headers, const char* headersEnd,
                        const char* name, char* out, size_t cap) {
    size_t nameLen = strlen(name);
    const char* line = headers;
    while (line < headersEnd) {
        const char* eol = strstr(line, "\r\n");
        if (!eol || eol > headersEnd) break;
        if ((size_t)(eol - line) > nameLen && line[nameLen] == ':' &&
            strncasecmp(line, name, nameLen) == 0) {
            const char* v = line + nameLen + 1;
            while (v < eol && *v == ' ') v++;
            size_t len = (size_t)(eol - v);
            if (len >= cap) len = cap - 1;
            memcpy(out, v, len);
            out[len] = '\0';
            return true;
        }
        line = eol + 2;
    }
    return false;
}

// Sends s_req[0..reqLen) and reads one reply. On a 2xx the reply's
// signature and timestamp are verified before the status is returned;
// an unsigned or mis-signed 2xx is reported as -1 (fail closed), so a
// rogue server on the network cannot hand the clock a value.
// Each request uses its own TCP connection: the server closes after every
// reply anyway.
int Stra2us::roundTrip_(const char* uri, int reqLen,
                        const uint8_t*& body, size_t& bodyLen, bool checkFreshness) {
    body = nullptr;
    bodyLen = 0;

    S2Tcp tcp;
    if (!tcp.connect(host_, port_)) {
        setErr_("connect failed");
        return -1;
    }
    // Timed from here, with the connection already open: setting up the
    // connection is not part of a request's round trip.
    sentAtUs_ = micros();
    firstByteUs_ = sentAtUs_;
    int sent = 0;
    while (sent < reqLen) {
        int n = tcp.write((const uint8_t*)s_req + sent, reqLen - sent);
        if (n <= 0) { tcp.stop(); setErr_("send failed"); return -1; }
        sent += n;
    }

    size_t got = 0;
    long headerEnd = -1, contentLen = -1;
    unsigned long t0 = millis();
    while (millis() - t0 < REPLY_TIMEOUT_MS && got < sizeof(s_resp) - 1) {
        int avail = tcp.available();
        if (avail > 0) {
            size_t room = sizeof(s_resp) - 1 - got;
            int r = tcp.read(s_resp + got, (size_t)avail < room ? (size_t)avail : room);
            if (r > 0) {
                if (got == 0) firstByteUs_ = micros();
                got += (size_t)r;
            }
            s_resp[got] = '\0';
            if (headerEnd < 0) {
                const char* sep = strstr((const char*)s_resp, "\r\n\r\n");
                if (sep) {
                    headerEnd = (sep - (const char*)s_resp) + 4;
                    char cl[12];
                    if (headerValue((const char*)s_resp, sep + 2, "content-length", cl, sizeof(cl)))
                        contentLen = atol(cl);
                }
            }
            if (headerEnd >= 0 && contentLen >= 0 &&
                got >= (size_t)(headerEnd + contentLen)) break;
        } else if (!tcp.connected()) {
            break;
        } else {
            delay(5);
        }
    }
    tcp.stop();

    if (headerEnd < 0 || strncmp((const char*)s_resp, "HTTP/1.", 7) != 0) {
        setErr_("no reply");
        return -1;
    }
    int status = atoi((const char*)s_resp + 9);
    const char* headersEnd = (const char*)s_resp + headerEnd - 2;

    if (contentLen >= 0) {
        if (got < (size_t)(headerEnd + contentLen)) { setErr_("reply cut short"); return -1; }
        bodyLen = (size_t)contentLen;
    } else {
        bodyLen = got - (size_t)headerEnd;
    }
    body = s_resp + headerEnd;

    if (status / 100 != 2) {
        setErr_("http %d", status);
        return status;
    }

    char ts[16], sig[80], want[65];
    if (!headerValue((const char*)s_resp, headersEnd, "x-response-timestamp", ts, sizeof(ts)) ||
        !headerValue((const char*)s_resp, headersEnd, "x-response-signature", sig, sizeof(sig)) ||
        strlen(sig) != 64) {
        setErr_("reply not signed");
        return -1;
    }
    sign_(uri, body, bodyLen, ts, want);
    // Constant-time compare, so response timing leaks nothing about how
    // much of a forged signature was right.
    unsigned char diff = 0;
    for (int i = 0; i < 64; i++) diff |= (unsigned char)(tolower(sig[i]) ^ want[i]);
    if (diff != 0) {
        setErr_("bad reply signature");
        return -1;
    }
    // The freshness check compares the reply's timestamp with our clock.
    // GET /time is the one call that skips it, because there the device
    // may not have a clock yet; its echoed nonce does the same job.
    if (checkFreshness) {
        long skew = atol(ts) - s2Now();
        if (skew > MAX_SKEW_S || skew < -MAX_SKEW_S) {
            setErr_("stale reply");
            return -1;
        }
    }
    err_[0] = '\0';
    return status;
}

static uint32_t be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

// GETs a key and hands back the verified reply body, which stays valid
// until the next request. FOUND means "there is a value", of any type.
Stra2us::Result Stra2us::fetchRaw_(const char* fullKey, const uint8_t*& b, size_t& n) {
    if (!secretOk_) { setErr_("secret not set"); return FAILED; }

    char uri[160];
    if (snprintf(uri, sizeof(uri), "/kv/%s", fullKey) >= (int)sizeof(uri)) {
        setErr_("key too long");
        return FAILED;
    }
    char ts[16], sig[65];
    snprintf(ts, sizeof(ts), "%lu", (unsigned long)s2Now());
    sign_(uri, nullptr, 0, ts, sig);

    int reqLen = snprintf(s_req, sizeof(s_req),
        "GET %s HTTP/1.1\r\n"
        "Host: %s:%d\r\n"
        "X-Client-ID: %s\r\n"
        "X-Timestamp: %s\r\n"
        "X-Signature: %s\r\n"
        "Connection: close\r\n"
        "\r\n",
        uri, host_, port_, clientId_, ts, sig);
    if (reqLen >= (int)sizeof(s_req)) { setErr_("request too long"); return FAILED; }

    if (roundTrip_(uri, reqLen, b, n) != 200) return FAILED;
    if (n < 1) { setErr_("empty value"); return FAILED; }

    // An unset key is a 200 carrying the msgpack map {"status":"not_found"},
    // not a 404. Any map is treated as "no value here".
    if ((b[0] & 0xF0) == 0x80) return NOT_SET;
    return FOUND;
}

Stra2us::Result Stra2us::fetch_(const char* fullKey, double& out) {
    const uint8_t* b;
    size_t n;
    Result r = fetchRaw_(fullKey, b, n);
    if (r != FOUND) return r;

    // msgpack scalars. Strings are deliberately not accepted: a number
    // written with `stra2us put` is stored as text, and guessing at it
    // would hide the mistake. Write numbers with `stra2us set`.
    uint8_t t = b[0];
    if (t <= 0x7F)                    { out = t;                          return FOUND; }
    if ((t & 0xE0) == 0xE0)           { out = (int8_t)t;                  return FOUND; }
    if (t == 0xCC && n >= 2)          { out = b[1];                       return FOUND; }
    if (t == 0xCD && n >= 3)          { out = (uint16_t)((b[1] << 8) | b[2]); return FOUND; }
    if (t == 0xCE && n >= 5)          { out = be32(b + 1);                return FOUND; }
    if (t == 0xD0 && n >= 2)          { out = (int8_t)b[1];               return FOUND; }
    if (t == 0xD1 && n >= 3)          { out = (int16_t)((b[1] << 8) | b[2]); return FOUND; }
    if (t == 0xD2 && n >= 5)          { out = (int32_t)be32(b + 1);       return FOUND; }
    if (t == 0xCA && n >= 5) {
        uint32_t v = be32(b + 1);
        float f;
        memcpy(&f, &v, 4);
        out = f;
        return FOUND;
    }
    if (t == 0xCB && n >= 9) {
        uint64_t v = ((uint64_t)be32(b + 1) << 32) | be32(b + 5);
        double d;
        memcpy(&d, &v, 8);
        out = d;
        return FOUND;
    }
    setErr_("value is not a number");
    return FAILED;
}

Stra2us::Result Stra2us::getNumber(const char* key, double& out) {
    char full[128];
    if (snprintf(full, sizeof(full), "%s/%s/%s", app_, device_, key) >= (int)sizeof(full)) {
        setErr_("key too long");
        return FAILED;
    }
    Result r = fetch_(full, out);
    if (r != NOT_SET) return r;

    // App-wide values live under <app>/public/, not directly under <app>/.
    snprintf(full, sizeof(full), "%s/public/%s", app_, key);
    return fetch_(full, out);
}

Stra2us::Result Stra2us::getOwnNumber(const char* key, double& out) {
    char full[128];
    if (snprintf(full, sizeof(full), "%s/%s/%s", app_, device_, key) >= (int)sizeof(full)) {
        setErr_("key too long");
        return FAILED;
    }
    return fetch_(full, out);
}

Stra2us::Result Stra2us::getOwnText(const char* key, char* out, size_t outSize) {
    char full[128];
    if (snprintf(full, sizeof(full), "%s/%s/%s", app_, device_, key) >= (int)sizeof(full)) {
        setErr_("key too long");
        return FAILED;
    }
    const uint8_t* b;
    size_t n;
    Result r = fetchRaw_(full, b, n);
    if (r != FOUND) return r;

    // msgpack strings: fixstr (up to 31 bytes), str8 (up to 255) and
    // str16. A value near 255 bytes can arrive as either of the last two.
    size_t start, len;
    uint8_t t = b[0];
    if ((t & 0xE0) == 0xA0)      { start = 1; len = t & 0x1F; }
    else if (t == 0xD9 && n >= 2) { start = 2; len = b[1]; }
    else if (t == 0xDA && n >= 3) { start = 3; len = ((size_t)b[1] << 8) | b[2]; }
    else { setErr_("value is not text"); return FAILED; }
    if (n != start + len) { setErr_("text is cut short"); return FAILED; }
    if (len + 1 > outSize) { setErr_("text too long"); return FAILED; }
    memcpy(out, b + start, len);
    out[len] = '\0';
    return FOUND;
}

int Stra2us::setOwnNumber(const char* key, double value) {
    if (!secretOk_) { setErr_("secret not set"); return -1; }

    char uri[160];
    if (snprintf(uri, sizeof(uri), "/kv/%s/%s/%s", app_, device_, key) >= (int)sizeof(uri)) {
        setErr_("key too long");
        return -1;
    }

    // msgpack float64: marker 0xCB, then the IEEE-754 bits, big-endian.
    uint8_t body[9];
    uint64_t bits;
    memcpy(&bits, &value, 8);
    body[0] = 0xCB;
    for (int i = 0; i < 8; i++) body[1 + i] = (uint8_t)(bits >> (56 - 8 * i));

    char ts[16], sig[65];
    snprintf(ts, sizeof(ts), "%lu", (unsigned long)s2Now());
    sign_(uri, body, sizeof(body), ts, sig);

    // The body is binary (it can contain zero bytes), so it is appended
    // with memcpy after the text headers rather than through snprintf.
    int headLen = snprintf(s_req, sizeof(s_req),
        "POST %s HTTP/1.1\r\n"
        "Host: %s:%d\r\n"
        "Content-Type: application/x-msgpack\r\n"
        "Content-Length: %u\r\n"
        "X-Client-ID: %s\r\n"
        "X-Timestamp: %s\r\n"
        "X-Signature: %s\r\n"
        "Connection: close\r\n"
        "\r\n",
        uri, host_, port_, (unsigned)sizeof(body), clientId_, ts, sig);
    if (headLen + (int)sizeof(body) >= (int)sizeof(s_req)) { setErr_("request too long"); return -1; }
    memcpy(s_req + headLen, body, sizeof(body));

    const uint8_t* b;
    size_t n;
    return roundTrip_(uri, headLen + (int)sizeof(body), b, n);
}

// A hardware random 32-bit value, for the time request's nonce.
static uint32_t s2Random() {
#if defined(PLATFORM_ID)
    return HAL_RNG_GetRandomNumber();
#else
    return esp_random();
#endif
}

// Just enough msgpack to read the /time reply: a map of short string keys
// to strings and unsigned integers. `p` is advanced past one value. Returns
// false on anything this does not understand, so an unexpected reply fails
// cleanly rather than being misread.
static bool mpStr(const uint8_t*& p, const uint8_t* end, const uint8_t*& str, size_t& len) {
    if (p >= end) return false;
    uint8_t t = *p++;
    if ((t & 0xE0) == 0xA0) len = t & 0x1F;
    else if (t == 0xD9 && p < end) len = *p++;
    else return false;
    if (p + len > end) return false;
    str = p;
    p += len;
    return true;
}

static bool mpUint(const uint8_t*& p, const uint8_t* end, uint64_t& out) {
    if (p >= end) return false;
    uint8_t t = *p++;
    int n;
    if (t <= 0x7F) { out = t; return true; }
    else if (t == 0xCC) n = 1;
    else if (t == 0xCD) n = 2;
    else if (t == 0xCE) n = 4;
    else if (t == 0xCF) n = 8;
    else return false;
    if (p + n > end) return false;
    out = 0;
    for (int i = 0; i < n; i++) out = (out << 8) | *p++;
    return true;
}

// Skips one value of a kind the server might add later (the spec says
// clients must ignore keys they do not recognise): nil, bool, any integer,
// float, or string. Containers are not expected in this reply.
static bool mpSkip(const uint8_t*& p, const uint8_t* end) {
    if (p >= end) return false;
    uint8_t t = *p;
    if (t <= 0x7F || t >= 0xE0 || t == 0xC0 || t == 0xC2 || t == 0xC3) { p++; return true; }
    if ((t & 0xE0) == 0xA0 || t == 0xD9) { const uint8_t* s; size_t l; return mpStr(p, end, s, l); }
    int n = (t == 0xCC || t == 0xD0) ? 1 : (t == 0xCD || t == 0xD1) ? 2 :
            (t == 0xCE || t == 0xD2 || t == 0xCA) ? 4 : (t == 0xCF || t == 0xD3 || t == 0xCB) ? 8 : -1;
    if (n < 0 || p + 1 + n > end) return false;
    p += 1 + n;
    return true;
}

bool Stra2us::getTime(int64_t& serverMs, uint32_t& atMicros, long& rttMs) {
    if (!secretOk_) { setErr_("secret not set"); return false; }

    // 24 characters from the 64 the server allows: 144 bits of randomness.
    static const char ALPHABET[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    char nonce[25];
    for (int i = 0; i < 24; i += 4) {
        uint32_t r = s2Random();
        for (int k = 0; k < 4; k++) nonce[i + k] = ALPHABET[(r >> (6 * k)) & 63];
    }
    nonce[24] = '\0';

    // The usual signature, with the nonce where the timestamp would be.
    static const char URI[] = "/time";
    char sig[65];
    sign_(URI, nullptr, 0, nonce, sig);

    int reqLen = snprintf(s_req, sizeof(s_req),
        "GET %s HTTP/1.1\r\n"
        "Host: %s:%d\r\n"
        "X-Client-ID: %s\r\n"
        "X-Nonce: %s\r\n"
        "X-Signature: %s\r\n"
        "Connection: close\r\n"
        "\r\n",
        URI, host_, port_, clientId_, nonce, sig);
    if (reqLen >= (int)sizeof(s_req)) { setErr_("request too long"); return false; }

    const uint8_t* b;
    size_t n;
    if (roundTrip_(URI, reqLen, b, n, false) != 200) return false;

    const uint8_t* p = b;
    const uint8_t* end = b + n;
    if (p >= end || (*p & 0xF0) != 0x80) { setErr_("time reply is not a map"); return false; }
    int pairs = *p++ & 0x0F;
    bool haveNonce = false, haveRx = false, haveTx = false;
    uint64_t rx = 0, tx = 0;
    for (int i = 0; i < pairs; i++) {
        const uint8_t* key; size_t keyLen;
        if (!mpStr(p, end, key, keyLen)) { setErr_("bad time reply"); return false; }
        if (keyLen == 5 && memcmp(key, "nonce", 5) == 0) {
            const uint8_t* v; size_t vLen;
            if (!mpStr(p, end, v, vLen)) { setErr_("bad time reply"); return false; }
            // The whole point of the nonce: a recorded reply carries a
            // different one and is refused here.
            if (vLen != 24 || memcmp(v, nonce, 24) != 0) { setErr_("time reply nonce mismatch"); return false; }
            haveNonce = true;
        } else if (keyLen == 5 && memcmp(key, "rx_ms", 5) == 0) {
            if (!mpUint(p, end, rx)) { setErr_("bad time reply"); return false; }
            haveRx = true;
        } else if (keyLen == 5 && memcmp(key, "tx_ms", 5) == 0) {
            if (!mpUint(p, end, tx)) { setErr_("bad time reply"); return false; }
            haveTx = true;
        } else if (!mpSkip(p, end)) {
            setErr_("bad time reply");
            return false;
        }
    }
    if (!haveNonce || !haveRx || !haveTx || tx < rx) { setErr_("incomplete time reply"); return false; }

    // Round trip = what we waited, less what the server spent. Clamped at
    // zero: millisecond rounding on a fast local link can make it -1.
    long waitedMs = (long)((uint32_t)(firstByteUs_ - sentAtUs_) / 1000);
    rttMs = waitedMs - (long)(tx - rx);
    if (rttMs < 0) rttMs = 0;
    serverMs = (int64_t)tx + rttMs / 2;
    atMicros = firstByteUs_;
    return true;
}

int Stra2us::publish(const char* topic, const char* text, uint32_t ttlSeconds) {
    if (!secretOk_) { setErr_("secret not set"); return -1; }

    char uri[96];
    if (snprintf(uri, sizeof(uri), "/q/%s", topic) >= (int)sizeof(uri)) {
        setErr_("topic too long");
        return -1;
    }
    size_t bodyLen = strlen(text);
    char ts[16], sig[65];
    snprintf(ts, sizeof(ts), "%lu", (unsigned long)s2Now());
    sign_(uri, (const uint8_t*)text, bodyLen, ts, sig);

    // The TTL travels as a query string on the request line ONLY. The
    // signature above, and the server's signature on its reply, both
    // cover the bare path: the server signs and verifies request.url.path,
    // which excludes the query. So `uri` stays exactly "/q/<topic>" for
    // sign_() and roundTrip_(), and the query gets its own small buffer
    // rather than being appended to it.
    char query[24] = "";
    if (ttlSeconds > 0) snprintf(query, sizeof(query), "?ttl=%lu", (unsigned long)ttlSeconds);

    int reqLen = snprintf(s_req, sizeof(s_req),
        "POST %s%s HTTP/1.1\r\n"
        "Host: %s:%d\r\n"
        "Content-Type: text/plain\r\n"
        "Content-Length: %u\r\n"
        "X-Client-ID: %s\r\n"
        "X-Timestamp: %s\r\n"
        "X-Signature: %s\r\n"
        "Connection: close\r\n"
        "\r\n"
        "%s",
        uri, query, host_, port_, (unsigned)bodyLen, clientId_, ts, sig, text);
    if (reqLen >= (int)sizeof(s_req)) { setErr_("message too long"); return -1; }

    const uint8_t* b;
    size_t n;
    return roundTrip_(uri, reqLen, b, n);
}
