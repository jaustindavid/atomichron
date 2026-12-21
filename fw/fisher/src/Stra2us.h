// Slim Stra2us client for atomichron clocks.
//
// Stra2us is a small key-value and message-queue service. Every request
// is signed with a per-device shared secret (HMAC-SHA256), and the server
// signs its replies with the same secret, so neither side can be faked by
// someone without it. Transport is plain HTTP; the signatures are the
// security, not TLS.
//
// This is deliberately NOT critterchron's Stra2usClient. That one is ~1300
// lines and carries a config cache, a telemetry thread contract, script
// OTA, encrypted values and an error log — none of which a clock that
// wakes its radio for a few seconds every few hours needs. This one does
// three things, all blocking, all on the caller's thread:
//   - read one numeric value (per-device first, then the app-wide default)
//   - publish one line of text to a topic
//   - verify the server's signature on every reply
// The wire format matches critterchron's client and the server's
// docs/client_spec.md.
//
// The device clock must be correct before any call: requests carry a
// timestamp and the server rejects anything more than 300 s out.

#pragma once

// Builds for both clock families: Particle (fisher) and Arduino-ESP32
// (marten). The two differ only in the TCP client class and where the
// current time comes from; see the top of Stra2us.cpp.
#if defined(PLATFORM_ID)    // set by every Particle Device OS build
#include "Particle.h"
#else
#include <Arduino.h>
#include <WiFi.h>
#endif

class Stra2us {
public:
    enum Result {
        FOUND,      // value read and verified
        NOT_SET,    // the server answered, and the key is not set
        FAILED,     // no trustworthy answer (network, signature, type...)
    };

    // The strings are not copied and must outlive the object.
    Stra2us(const char* host, int port, const char* clientId,
            const char* secretHex, const char* app, const char* device);

    // Reads <app>/<device>/<key>, and if that is not set, <app>/public/<key>.
    // Accepts any msgpack integer or float.
    //
    // FAILED is kept distinct from NOT_SET on purpose. critterchron's
    // client treats a failed per-device read as "not set" and falls
    // through to the app-wide value; for a clock that would mean one
    // dropped packet could swap a device's own timezone for the fleet
    // default. Here a failure means "keep what you had".
    Result getNumber(const char* key, double& out);

    // The device's own storage: <app>/<device>/<key> only, with NO fall-back
    // to the app-wide value. Stra2us is the one place a clock can keep
    // something through a reset or a flat battery, so this is for values a
    // clock measures about itself and wants back at its next boot. Reading
    // an app-wide value here would be wrong: one board's measurement is
    // not another board's.
    Result getOwnNumber(const char* key, double& out);

    // Writes a number to <app>/<device>/<key>. Returns the HTTP status
    // (200 on success), or -1 if there was no trustworthy reply. Stored as
    // a msgpack float64, which getNumber/getOwnNumber read back exactly.
    int setOwnNumber(const char* key, double value);

    // POSTs text to a topic. Returns the HTTP status (200 on success), or
    // -1 if there was no trustworthy reply.
    //
    // ttlSeconds is how long the server keeps the message; 0 leaves it to
    // the server's default (one hour). The server's maximum is 604800,
    // seven days. A clock that reports every few hours needs this: at the
    // default, each report would be gone before the next one arrived.
    int publish(const char* topic, const char* text, uint32_t ttlSeconds = 0);

    // Why the last call failed; empty after a success.
    const char* lastError() const { return err_; }

private:
    Result fetch_(const char* fullKey, double& out);
    int roundTrip_(const char* uri, int reqLen,
                   const uint8_t*& body, size_t& bodyLen);
    void sign_(const char* uri, const uint8_t* body, size_t bodyLen,
               const char* ts, char outHex[65]);
    void setErr_(const char* fmt, ...);

    const char* host_;
    int         port_;
    const char* clientId_;
    const char* app_;
    const char* device_;
    uint8_t     secret_[32];
    bool        secretOk_;
    char        err_[48];
};
