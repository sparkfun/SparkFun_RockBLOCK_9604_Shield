/*
  SparkFun RockBLOCK 9604 Shield - Example21_9604_Satellite_SBD_WiFi_Gateway

  SbdPortal.h: the parts of Example21 which are the same for Arduino and ESP-IDF:
    * SHA-256, and the random WiFi password (generated once, stored in NVS)
    * A small, strict JSON reader for the commands from the web page, and a JSON string writer
    * Checking the messages from the web page (length, characters)
    * Formatting the received (MT) message as text or ASCII-encoded hex
    * The web page connections: which connection has the 'write' privileges, and its session token
    * The shared state sent to every web page (RMC data, SBD status, MT message, waiting message count)
    * The command queue: commands are checked here (in the web server task) and carried out in the main loop

  The same file is used by the Arduino and the ESP-IDF example: keep the two copies identical.

  License: Please see LICENSE.md in the root of this repo for details.
*/

#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "esp_random.h"        // esp_fill_random, esp_random
#include "bootloader_random.h" // bootloader_random_enable / disable: an entropy source for the RNG before WiFi starts
#include "nvs.h"
#include "nvs_flash.h"

namespace SbdPortal
{

// ------------------------------------------------------------------------------------------------
// Limits

static const size_t MO_MAX_LENGTH = 340;   // IRIDIUM_9604_SBD_MAX_MO_LENGTH: the largest message we can send (bytes)
static const size_t MO_MAX_HEX_LENGTH = 2 * MO_MAX_LENGTH; // The longest message from the web page: 680 HEX digits
                                          // (sent as 340 binary bytes). A text message is up to MO_MAX_LENGTH characters
static const size_t MT_MAX_LENGTH = 270;   // IRIDIUM_9604_SBD_MAX_MT_LENGTH: the largest message we can receive
static const size_t MAX_WS_FRAME = 1024;   // The largest WebSocket message accepted from a web page
static const int MAX_CONNECTIONS = 8;      // The most web page connections (WebSockets) at once: two per user
static const int PASSWORD_LENGTH = 16;     // WiFi password: 16 characters from a 32 character alphabet = 80 bits

// ------------------------------------------------------------------------------------------------
// SHA-256 (FIPS 180-4). A small, self-contained implementation, so the example does not depend on the
// mbedTLS / PSA crypto API of a particular ESP-IDF version

class Sha256
{
public:
    Sha256() { reset(); }

    void reset()
    {
        static const uint32_t init[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                         0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
        memcpy(_h, init, sizeof(_h));
        _bufLen = 0;
        _totalLen = 0;
    }

    void update(const uint8_t *data, size_t len)
    {
        _totalLen += len;
        while (len > 0)
        {
            size_t n = 64 - _bufLen;
            if (n > len)
                n = len;
            memcpy(&_buf[_bufLen], data, n);
            _bufLen += n;
            data += n;
            len -= n;
            if (_bufLen == 64)
            {
                block(_buf);
                _bufLen = 0;
            }
        }
    }

    void finish(uint8_t digest[32])
    {
        uint64_t bitLen = _totalLen * 8;
        uint8_t pad = 0x80;
        update(&pad, 1);
        uint8_t zero = 0;
        while (_bufLen != 56)
            update(&zero, 1);
        uint8_t lenBytes[8];
        for (int i = 0; i < 8; i++)
            lenBytes[i] = (uint8_t)(bitLen >> (56 - (8 * i)));
        update(lenBytes, 8);
        for (int i = 0; i < 8; i++)
        {
            digest[(4 * i) + 0] = (uint8_t)(_h[i] >> 24);
            digest[(4 * i) + 1] = (uint8_t)(_h[i] >> 16);
            digest[(4 * i) + 2] = (uint8_t)(_h[i] >> 8);
            digest[(4 * i) + 3] = (uint8_t)(_h[i]);
        }
    }

private:
    uint32_t _h[8];
    uint8_t _buf[64];
    size_t _bufLen;
    uint64_t _totalLen;

    static uint32_t ror(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

    void block(const uint8_t *p)
    {
        static const uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; i++)
            w[i] = ((uint32_t)p[4 * i] << 24) | ((uint32_t)p[(4 * i) + 1] << 16) | ((uint32_t)p[(4 * i) + 2] << 8) |
                   (uint32_t)p[(4 * i) + 3];
        for (int i = 16; i < 64; i++)
        {
            uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = _h[0], b = _h[1], c = _h[2], d = _h[3], e = _h[4], f = _h[5], g = _h[6], h = _h[7];
        for (int i = 0; i < 64; i++)
        {
            uint32_t S1 = ror(e, 6) ^ ror(e, 11) ^ ror(e, 25);
            uint32_t ch = (e & f) ^ (~e & g);
            uint32_t t1 = h + S1 + ch + k[i] + w[i];
            uint32_t S0 = ror(a, 2) ^ ror(a, 13) ^ ror(a, 22);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = S0 + maj;
            h = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        _h[0] += a;
        _h[1] += b;
        _h[2] += c;
        _h[3] += d;
        _h[4] += e;
        _h[5] += f;
        _h[6] += g;
        _h[7] += h;
    }
};

// ------------------------------------------------------------------------------------------------
// The WiFi password

// The password alphabet: 32 characters, without the look-alikes 0 / O, 1 / I / L
static const char PASSWORD_ALPHABET[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";

// Make a password from a 32 byte hash: 5 bits per character
inline void passwordFromHash(const uint8_t hash[32], char out[PASSWORD_LENGTH + 1])
{
    for (int i = 0; i < PASSWORD_LENGTH; i++)
    {
        int bit = 5 * i;
        uint16_t v = ((uint16_t)hash[bit / 8] << 8) | hash[(bit / 8) + 1];
        out[i] = PASSWORD_ALPHABET[(v >> (11 - (bit % 8))) & 0x1F];
    }
    out[PASSWORD_LENGTH] = 0;
}

// Generate a new random password: SHA-256(32 random bytes + IMEI).
// The random bytes come from the ESP32-S3 hardware random number generator. Its output is only truly random while an
// entropy source is running (the WiFi / Bluetooth radio, or the internal noise source enabled by
// bootloader_random_enable). This is called before WiFi starts, so the noise source is enabled here.
// The IMEI is mixed in - not used as a seed - so the password can not be worked out from the IMEI.
inline void generatePassword(const char *imei, char out[PASSWORD_LENGTH + 1])
{
    uint8_t randomBytes[32];
    bootloader_random_enable();
    esp_fill_random(randomBytes, sizeof(randomBytes));
    bootloader_random_disable(); // Must be disabled before WiFi or the ADC are used

    Sha256 sha;
    sha.update(randomBytes, sizeof(randomBytes));
    sha.update((const uint8_t *)imei, strlen(imei));
    uint8_t hash[32];
    sha.finish(hash);
    passwordFromHash(hash, out);

    memset(randomBytes, 0, sizeof(randomBytes));
    memset(hash, 0, sizeof(hash));
}

// Is this a valid stored password? (16 characters from the alphabet)
inline bool isValidPassword(const char *pw)
{
    if (strlen(pw) != PASSWORD_LENGTH)
        return false;
    for (int i = 0; i < PASSWORD_LENGTH; i++)
        if (strchr(PASSWORD_ALPHABET, pw[i]) == nullptr)
            return false;
    return true;
}

// Read the password from NVS. If there is no valid password stored - or newPassword is true (the factory reset) -
// generate a new one and store it. Returns true on success. *generated is set true if a new password was generated
inline bool loadOrCreatePassword(const char *imei, bool newPassword, char out[PASSWORD_LENGTH + 1], bool *generated)
{
    *generated = false;
    esp_err_t err = nvs_flash_init(); // (Arduino has already done this. A second call does no harm)
    if ((err == ESP_ERR_NVS_NO_FREE_PAGES) || (err == ESP_ERR_NVS_NEW_VERSION_FOUND))
    {
        nvs_flash_erase();
        err = nvs_flash_init();
    }
    if (err != ESP_OK)
        return false;

    nvs_handle_t handle;
    if (nvs_open("rb9604", NVS_READWRITE, &handle) != ESP_OK)
        return false;

    bool ok = false;
    if (!newPassword)
    {
        size_t len = PASSWORD_LENGTH + 1;
        if ((nvs_get_str(handle, "wifi_pw", out, &len) == ESP_OK) && isValidPassword(out))
            ok = true;
    }
    if (!ok)
    {
        generatePassword(imei, out);
        ok = (nvs_set_str(handle, "wifi_pw", out) == ESP_OK) && (nvs_commit(handle) == ESP_OK);
        *generated = ok;
    }
    nvs_close(handle);
    return ok;
}

// ------------------------------------------------------------------------------------------------
// Text helpers

// Is c allowed in a message we send? Printable ASCII, CR and LF (one byte per character)
inline bool isAllowedMOChar(char c) { return ((c >= 0x20) && (c <= 0x7E)) || (c == '\r') || (c == '\n'); }

// Is msg (len characters) made only of pairs of HEX digits ("0"-"9", "A"-"F" - upper case, at least one pair)?
// If it is, it is sent as binary (see hexToBinary)
inline bool isHexPairs(const char *msg, size_t len)
{
    if ((msg == nullptr) || (len == 0) || ((len % 2) != 0))
        return false;
    for (size_t i = 0; i < len; i++)
    {
        char c = msg[i];
        if (!(((c >= '0') && (c <= '9')) || ((c >= 'A') && (c <= 'F'))))
            return false;
    }
    return true;
}

// Check a message from the web page: printable ASCII, CR and LF only. A text message is up to 340 characters
// (340 bytes). A binary message (pairs of HEX digits) is up to 680 HEX digits (340 bytes)
inline bool isValidMessage(const std::string &msg)
{
    if (msg.size() > MO_MAX_HEX_LENGTH)
        return false;
    for (char c : msg)
        if (!isAllowedMOChar(c))
            return false;
    return (msg.size() <= MO_MAX_LENGTH) || isHexPairs(msg.data(), msg.size());
}

// A message made only of pairs of HEX digits ("0"-"9", "A"-"F" - upper case, at least one pair, nothing else) is sent
// as binary: e.g. "48656C6C6F" is sent as the five bytes 0x48 0x65 0x6C 0x6C 0x6F. Returns true, and the bytes in out
// (outLen of them), if msg is such a message. Otherwise returns false: msg is sent as text
inline bool hexToBinary(const char *msg, uint8_t *out, size_t outSize, size_t &outLen)
{
    outLen = 0;
    if (msg == nullptr)
        return false;
    size_t len = strlen(msg);
    if (!isHexPairs(msg, len) || ((len / 2) > outSize))
        return false;
    for (size_t i = 0; i < len; i += 2)
    {
        uint8_t hi = (msg[i] <= '9') ? (msg[i] - '0') : (msg[i] - 'A' + 10);
        uint8_t lo = (msg[i + 1] <= '9') ? (msg[i + 1] - '0') : (msg[i + 1] - 'A' + 10);
        out[outLen++] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

// Format a received (MT) message. If every byte is printable ASCII (0x20 - 0x7E, CR, LF, TAB), it is shown as text.
// Otherwise, the whole message is shown as ASCII-encoded hex: two characters (0-F) per byte, no separators
inline void formatMT(const uint8_t *data, size_t len, std::string &out, bool &isHex)
{
    isHex = false;
    for (size_t i = 0; i < len; i++)
    {
        uint8_t c = data[i];
        if (!(((c >= 0x20) && (c <= 0x7E)) || (c == '\r') || (c == '\n') || (c == '\t')))
        {
            isHex = true;
            break;
        }
    }
    out.clear();
    if (isHex)
    {
        static const char hexDigits[] = "0123456789ABCDEF";
        out.reserve(len * 2);
        for (size_t i = 0; i < len; i++)
        {
            out += hexDigits[data[i] >> 4];
            out += hexDigits[data[i] & 0x0F];
        }
    }
    else
        out.assign((const char *)data, len);
}

// Append a JSON string (with quotes) to out
inline void jsonString(std::string &out, const char *s, size_t len)
{
    out += '"';
    for (size_t i = 0; i < len; i++)
    {
        unsigned char c = (unsigned char)s[i];
        switch (c)
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if ((c < 0x20) || (c > 0x7E))
            {
                char esc[8];
                snprintf(esc, sizeof(esc), "\\u%04X", c);
                out += esc;
            }
            else
                out += (char)c;
        }
    }
    out += '"';
}
inline void jsonString(std::string &out, const std::string &s) { jsonString(out, s.data(), s.size()); }

// ------------------------------------------------------------------------------------------------
// A small, strict reader for the JSON commands from the web page: {"t":"send","token":"...","msg":"..."}
// Only a single flat object is accepted. Only string values are kept (others are skipped).
// Characters outside printable ASCII are rejected. Any error rejects the whole command.

class JsonCommand
{
public:
    std::string t, token, msg;
    bool hasMsg = false;

    bool parse(const char *json, size_t len)
    {
        _p = json;
        _end = json + len;
        skipWs();
        if (!take('{'))
            return false;
        skipWs();
        if (take('}'))
            return atEnd();
        while (true)
        {
            std::string key;
            if (!readString(key, 16))
                return false;
            skipWs();
            if (!take(':'))
                return false;
            skipWs();
            if ((_p < _end) && (*_p == '"'))
            {
                std::string value;
                if (!readString(value, MO_MAX_HEX_LENGTH))
                    return false;
                if (key == "t")
                    t = value;
                else if (key == "token")
                    token = value;
                else if (key == "msg")
                {
                    msg = value;
                    hasMsg = true;
                }
            }
            else if (!skipLiteral())
                return false;
            skipWs();
            if (take(','))
            {
                skipWs();
                continue;
            }
            if (take('}'))
                return atEnd();
            return false;
        }
    }

private:
    const char *_p = nullptr;
    const char *_end = nullptr;

    void skipWs()
    {
        while ((_p < _end) && ((*_p == ' ') || (*_p == '\t') || (*_p == '\r') || (*_p == '\n')))
            _p++;
    }
    bool take(char c)
    {
        if ((_p < _end) && (*_p == c))
        {
            _p++;
            return true;
        }
        return false;
    }
    bool atEnd()
    {
        skipWs();
        return _p == _end;
    }
    // Numbers, true, false, null: skip them
    bool skipLiteral()
    {
        const char *start = _p;
        while ((_p < _end) && (((*_p >= '0') && (*_p <= '9')) || ((*_p >= 'a') && (*_p <= 'z')) || (*_p == '-') ||
                               (*_p == '+') || (*_p == '.') || (*_p == 'E')))
            _p++;
        return _p > start;
    }
    static int hexValue(char c)
    {
        if ((c >= '0') && (c <= '9'))
            return c - '0';
        if ((c >= 'a') && (c <= 'f'))
            return c - 'a' + 10;
        if ((c >= 'A') && (c <= 'F'))
            return c - 'A' + 10;
        return -1;
    }
    bool readString(std::string &out, size_t maxLen)
    {
        out.clear();
        if (!take('"'))
            return false;
        while (_p < _end)
        {
            char c = *_p++;
            if (c == '"')
                return true;
            if (c == '\\')
            {
                if (_p >= _end)
                    return false;
                char e = *_p++;
                switch (e)
                {
                case '"': c = '"'; break;
                case '\\': c = '\\'; break;
                case '/': c = '/'; break;
                case 'n': c = '\n'; break;
                case 'r': c = '\r'; break;
                case 't': c = '\t'; break;
                case 'u':
                {
                    if ((_end - _p) < 4)
                        return false;
                    int v = 0;
                    for (int i = 0; i < 4; i++)
                    {
                        int h = hexValue(*_p++);
                        if (h < 0)
                            return false;
                        v = (v << 4) | h;
                    }
                    if (v > 0x7E)
                        return false; // ASCII only
                    c = (char)v;
                    break;
                }
                default:
                    return false;
                }
            }
            else if (((unsigned char)c < 0x20) || ((unsigned char)c > 0x7E))
                return false; // Raw control characters and non-ASCII are not allowed
            if (out.size() >= maxLen)
                return false;
            out += c;
        }
        return false; // No closing quote
    }
};

// ------------------------------------------------------------------------------------------------
// The commands which the web server task passes to the main loop

enum CommandType : uint8_t
{
    CMD_SEND, // Send a message (and receive any waiting message)
    CMD_CHECK // Check for messages (send nothing)
};

struct Command
{
    CommandType type;
    char msg[MO_MAX_HEX_LENGTH + 1]; // Text (up to 340 characters), or HEX digits (up to 680)
};

// ------------------------------------------------------------------------------------------------
// The shared state, the connections and the command queue. One instance: SbdPortal::Portal portal;
// Methods marked (web) are called from the web server task. Methods marked (main) are called from the main loop.
// A mutex protects everything shared between the two tasks.

class Portal
{
public:
    bool begin(const char *ssid)
    {
        _ssid = ssid;
        _mutex = xSemaphoreCreateMutex();
        _queue = xQueueCreate(1, sizeof(Command));
        return (_mutex != nullptr) && (_queue != nullptr);
    }

    // ---- Connections (web)

    // A web page connection has opened. Returns false if there are already MAX_CONNECTIONS (close it).
    // helloJson is the first message for this connection: its role ('write' or read only) and - for the 'write'
    // connection only - its session token. The first connection to open while there is no 'write' connection
    // gets the 'write' privileges
    bool onOpen(uint32_t id, std::string &helloJson)
    {
        lock();
        bool ok = (_numConnections < MAX_CONNECTIONS);
        bool write = false;
        if (ok)
        {
            _connections[_numConnections++] = id;
            if (_writer == 0)
            {
                _writer = id;
                newToken();
                write = true;
                _changed = true; // Tell the read only pages that the 'write' privileges have been taken
            }
        }
        helloJson = "{\"t\":\"hello\",\"ssid\":";
        jsonString(helloJson, _ssid);
        helloJson += write ? ",\"write\":true,\"token\":" : ",\"write\":false";
        if (write)
            jsonString(helloJson, _token, strlen(_token));
        helloJson += "}";
        unlock();
        return ok;
    }

    // A connection has closed. Returns true if it was a web page connection (the ESP-IDF example calls this for
    // every HTTP connection). If it was the 'write' connection, nobody has the 'write' privileges until the next
    // connection opens. The state ("writer":false) tells the read only pages: each one then reconnects after a short
    // random delay, and the first new connection gets the 'write' privileges
    bool onClose(uint32_t id)
    {
        bool found = false;
        lock();
        for (int i = 0; i < _numConnections; i++)
        {
            if (_connections[i] == id)
            {
                _connections[i] = _connections[--_numConnections];
                found = true;
                break;
            }
        }
        if (found && (_writer == id))
        {
            _writer = 0;
            memset(_token, 0, sizeof(_token));
            _changed = true; // Send the state to the other pages
        }
        unlock();
        return found;
    }

    // Copy the IDs of the open connections into ids (MAX_CONNECTIONS entries). Returns how many there are.
    // (Used by the ESP-IDF example to send the state to every connection)
    int connectionIds(uint32_t ids[MAX_CONNECTIONS])
    {
        lock();
        int n = _numConnections;
        memcpy(ids, _connections, n * sizeof(uint32_t));
        unlock();
        return n;
    }

    // A message from a web page. Checks it, and queues the command for the main loop.
    // Returns false - with a reason in rejectJson - if the command is rejected
    bool onMessage(uint32_t id, const char *data, size_t len, std::string &rejectJson)
    {
        const char *reason = nullptr;
        JsonCommand cmd;
        Command queued;
        memset(&queued, 0, sizeof(queued));

        if (len > MAX_WS_FRAME)
            reason = "Message too long";
        else if (!cmd.parse(data, len))
            reason = "Invalid command";
        else if ((cmd.t != "send") && (cmd.t != "check"))
            reason = "Unknown command";
        else if (cmd.hasMsg && !isValidMessage(cmd.msg))
            reason = "The message must be up to 340 printable ASCII characters, or up to 680 HEX digits (binary)";

        if (reason == nullptr)
        {
            lock();
            if ((id != _writer) || (_writer == 0) || (cmd.token.size() != (sizeof(_token) - 1)) ||
                !tokensMatch(cmd.token.c_str(), _token))
                reason = "Read only: this page does not have the 'write' privileges";
            else if (_busy)
                reason = "An SBD session is already in progress";
            else
            {
                // An empty message is a mailbox check
                queued.type = ((cmd.t == "send") && !cmd.msg.empty()) ? CMD_SEND : CMD_CHECK;
                if (queued.type == CMD_SEND)
                    memcpy(queued.msg, cmd.msg.data(), cmd.msg.size());
                if (xQueueSend(_queue, &queued, 0) == pdTRUE)
                {
                    _busy = true; // Set now, so a second command is rejected straight away
                    _status = "SBD started";
                    _changed = true;
                }
                else
                    reason = "An SBD session is already in progress";
            }
            unlock();
        }

        if (reason != nullptr)
        {
            rejectJson = "{\"t\":\"reject\",\"msg\":";
            jsonString(rejectJson, reason, strlen(reason));
            rejectJson += "}";
            return false;
        }
        return true;
    }

    // The current state, as JSON, for a new connection (web) or for all connections (main)
    std::string stateJson()
    {
        lock();
        std::string j = "{\"t\":\"state\",\"time\":";
        jsonString(j, _time);
        j += ",\"date\":";
        jsonString(j, _date);
        j += ",\"lat\":";
        jsonString(j, _lat);
        j += ",\"ns\":";
        jsonString(j, _ns);
        j += ",\"lon\":";
        jsonString(j, _lon);
        j += ",\"ew\":";
        jsonString(j, _ew);
        j += (_writer != 0) ? ",\"writer\":true" : ",\"writer\":false"; // Does a page have the 'write' privileges?
        j += _busy ? ",\"busy\":true" : ",\"busy\":false";
        j += ",\"status\":";
        jsonString(j, _status);
        char num[24];
        snprintf(num, sizeof(num), ",\"waiting\":%d", _waiting);
        j += num;
        j += ",\"mt\":";
        jsonString(j, _mt);
        j += _mtHex ? ",\"mtHex\":true}" : ",\"mtHex\":false}";
        unlock();
        return j;
    }

    // ---- Main loop

    // Has the state changed since the last call? (The main loop then sends stateJson() to all connections)
    bool takeChanged()
    {
        lock();
        bool c = _changed;
        _changed = false;
        unlock();
        return c;
    }

    // Get the next queued command, if any
    bool nextCommand(Command &cmd) { return xQueueReceive(_queue, &cmd, 0) == pdTRUE; }

    // Update the RMC data. time: hhmmss.ss; date: ddmmyy; lat / lon: degrees (from the library); ns / ew: N S E W.
    // Empty fields are not available
    void setRMC(const char *time, const char *date, const char *lat, const char *ns, const char *lon, const char *ew)
    {
        char buf[24];
        lock();
        if (strlen(time) >= 6)
        {
            snprintf(buf, sizeof(buf), "%.2s:%.2s:%.2s", &time[0], &time[2], &time[4]);
            _time = buf;
        }
        else
            _time.clear();
        if (strlen(date) == 6)
        {
            snprintf(buf, sizeof(buf), "20%.2s/%.2s/%.2s", &date[4], &date[2], &date[0]);
            _date = buf;
        }
        else
            _date.clear();
        if ((lat[0] != 0) && (ns[0] != 0))
        {
            snprintf(buf, sizeof(buf), "%.7f", atof(lat));
            _lat = buf;
            _ns = ns;
        }
        else
        {
            _lat.clear();
            _ns.clear();
        }
        if ((lon[0] != 0) && (ew[0] != 0))
        {
            snprintf(buf, sizeof(buf), "%.7f", atof(lon));
            _lon = buf;
            _ew = ew;
        }
        else
        {
            _lon.clear();
            _ew.clear();
        }
        _changed = true;
        unlock();
    }

    // The SBD session has finished (or could not be started). mt: the received message (if any)
    void setSessionResult(const std::string &status, int waiting, const uint8_t *mt, size_t mtLen)
    {
        lock();
        _busy = false;
        _status = status;
        _waiting = waiting;
        if (mt != nullptr)
            formatMT(mt, mtLen, _mt, _mtHex);
        _changed = true;
        unlock();
    }

private:
    SemaphoreHandle_t _mutex = nullptr;
    QueueHandle_t _queue = nullptr;
    std::string _ssid;

    uint32_t _connections[MAX_CONNECTIONS];
    int _numConnections = 0;
    uint32_t _writer = 0; // The 'write' connection. 0 = none
    char _token[33] = {0}; // The 'write' connection's session token: 32 hex characters

    bool _busy = false;
    bool _changed = false;
    std::string _status;
    int _waiting = -1;
    std::string _mt;
    bool _mtHex = false;
    std::string _time, _date, _lat, _ns, _lon, _ew;

    void lock() { xSemaphoreTake(_mutex, portMAX_DELAY); }
    void unlock() { xSemaphoreGive(_mutex); }

    void newToken()
    {
        static const char hexDigits[] = "0123456789abcdef";
        uint8_t r[16];
        esp_fill_random(r, sizeof(r)); // WiFi is running: the RNG is truly random
        for (int i = 0; i < 16; i++)
        {
            _token[2 * i] = hexDigits[r[i] >> 4];
            _token[(2 * i) + 1] = hexDigits[r[i] & 0x0F];
        }
        _token[32] = 0;
    }

    // Compare the tokens in constant time
    static bool tokensMatch(const char *a, const char *b)
    {
        uint8_t diff = 0;
        for (int i = 0; i < 32; i++)
            diff |= (uint8_t)(a[i] ^ b[i]);
        return diff == 0;
    }
};

} // namespace SbdPortal
