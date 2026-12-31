// The home upload's parts that need no hardware: splitting the receiver's
// http:// address, building the request head, reading the answer with a size
// limit, confirming it, and the gap-safe rule for noting how far a record
// sent in pieces has gone. Tested on a PC against tools/upload_test.cpp.
//
// The sender itself (NetworkClient, send(MSG_DONTWAIT), the loop) stays in the
// sketch; these are the pieces around it that can go wrong quietly.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <initializer_list>

// ---------------------------------------------------------------------------
// The receiver's address
// ---------------------------------------------------------------------------

// Splits "http://host[:port]/target" into its pieces: host (no port), port
// (80 when none is given) and target (always starting with "/"; the part
// after the host, query and all). Only http:// is taken - https:// keeps the
// HTTPClient path in the sketch. False when it is not such an address, the
// port is not a number in 1..65535, or a piece does not fit its buffer (the
// capacities include the NUL; nothing is truncated).
static inline bool uploadSplitHttpUrl(const char* url, char* host, size_t hostCap,
                                      uint16_t& port, char* target, size_t targetCap) {
  static const char PREFIX[] = "http://";
  const size_t plen = sizeof(PREFIX) - 1;
  if (!url || strncmp(url, PREFIX, plen) != 0) return false;
  const char* p = url + plen;
  const char* end = p + strlen(p);

  // host: up to ':', '/', '?' or the end
  const char* h = p;
  while (h < end && *h != ':' && *h != '/' && *h != '?' && *h != '#') ++h;
  const size_t hlen = static_cast<size_t>(h - p);
  if (hlen == 0 || hlen + 1 > hostCap) return false;
  memcpy(host, p, hlen);
  host[hlen] = 0;
  p = h;

  port = 80;
  if (p < end && *p == ':') {
    ++p;
    const char* d = p;
    uint32_t v = 0;
    while (p < end && *p >= '0' && *p <= '9') {
      if (v > 65535UL) return false;                 // more digits than a port can hold
      v = v * 10 + static_cast<uint32_t>(*p++ - '0');
    }
    if (p == d || v < 1 || v > 65535) return false;  // nothing, 0, or past the port range
    port = static_cast<uint16_t>(v);
  }

  // target: from here on, always starting with "/" (an address with no path
  // still asks for "/")
  if (p == end) {
    if (1 + 1 > targetCap) return false;
    target[0] = '/';
    target[1] = 0;
    return true;
  }
  if (*p != '/') return false;                       // "http://host?x": no path, not taken
  const size_t tlen = static_cast<size_t>(end - p);
  if (tlen + 1 > targetCap) return false;
  memcpy(target, p, tlen);
  target[tlen] = 0;
  return true;
}

// ---------------------------------------------------------------------------
// The request head
// ---------------------------------------------------------------------------

// The request head the sender writes before the body: the request line and
// the same headers HTTPClient sent (Host, Content-Type, X-AirWatch-Token,
// X-AirWatch-Encoding when there is one, Content-Length, Connection: close),
// ending with the blank line. `encoding` is nullptr for none. Returns the
// head's length, or 0 when it does not fit in cap, or a value carries a CR,
// LF or NUL (that would end the head early or slip in another header).
static inline size_t uploadRequestHead(char* out, size_t cap, const char* host, uint16_t port,
                                       const char* target, const char* token,
                                       const char* encoding, size_t bodyLen) {
  if (!out || !host || !target || !token) return 0;
  for (const char* s : {host, target, token, encoding ? encoding : ""})
    for (const char* c = s; *c; ++c)
      if (*c == '\r' || *c == '\n') return 0;

  size_t n = 0;
  char num[48];
  auto add = [&n, &out, cap](const char* s) {
    if (n == static_cast<size_t>(-1)) return;               // already full
    const size_t k = strlen(s);
    if (n + k + 1 > cap) { n = static_cast<size_t>(-1); return; }
    memcpy(out + n, s, k);
    n += k;
  };
  auto addNum = [&n, cap, &num, &add](const char* pre, unsigned long long v, const char* post) {
    snprintf(num, sizeof(num), "%s%llu%s", pre, v, post);
    add(num);
  };

  add("POST ");
  add(target);
  add(" HTTP/1.1\r\n");
  add("Host: ");
  add(host);
  if (port != 80) {
    char pbuf[8];
    snprintf(pbuf, sizeof(pbuf), ":%u", static_cast<unsigned>(port));
    add(pbuf);
  }
  add("\r\n");
  add("Content-Type: text/plain; charset=utf-8\r\n");
  add("X-AirWatch-Token: ");
  add(token);
  add("\r\n");
  if (encoding && encoding[0]) {
    add("X-AirWatch-Encoding: ");
    add(encoding);
    add("\r\n");
  }
  addNum("Content-Length: ", static_cast<unsigned long long>(bodyLen), "\r\n");
  add("Connection: close\r\n");
  add("\r\n");
  if (n == static_cast<size_t>(-1) || n + 1 > cap) return 0;
  out[n] = 0;
  return n;
}

// ---------------------------------------------------------------------------
// The answer, read with a size limit
// ---------------------------------------------------------------------------

// Reads the receiver's HTTP answer from a socket in chunks of any size: the
// status line, the headers, then the body (Content-Length bytes, or all that
// arrives before the connection closes). Keeps at most cap - 1 bytes and
// NUL-terminates what it kept; an answer that grows past that, one that is
// not an HTTP answer, or one cut off before its body is complete fails the
// read - the upload is kept for next time, never guessed at.
//
//   UploadReply r;
//   r.begin(buf, sizeof(buf));
//   while (!r.done() && r.feed(p, n) && client.available()) client.read(...);
//   r.closed();                       // the connection ended
//   r.complete() && uploadAnswerOk(r.code(), r.body(), r.bodyLen(), ...)
class UploadReply {
 public:
  void begin(uint8_t* buf, size_t cap) {
    buf_ = buf;
    cap_ = cap;
    len_ = 0;
    lineStart_ = 0;
    bodyAt_ = 0;
    bodyWant_ = 0;
    haveCl_ = false;
    code_ = 0;
    state_ = STATUS;
    done_ = false;
    failed_ = false;
    if (cap_ && buf_) buf_[0] = 0;
  }
  // Adds what came in. False once the answer is complete or the read has
  // failed; feeding then does nothing more.
  bool feed(const uint8_t* p, size_t n) {
    if (!buf_ || !cap_ || done_ || failed_) return false;
    for (; n && !done_ && !failed_; ++p, --n) {
      if (len_ >= cap_ - 1) { failed_ = true; break; }   // past the limit
      const char c = static_cast<char>(*p);
      buf_[len_] = c;
      if (c == '\n') {
        parseLine(len_);                       // the index of the "\n" itself
        if (failed_) break;
      }
      ++len_;
      if (state_ == BODY && haveCl_ && len_ - bodyAt_ >= bodyWant_) done_ = true;
    }
    buf_[len_ < cap_ - 1 ? len_ : cap_ - 1] = 0;
    return !done_ && !failed_;
  }
  // The connection ended: what arrived is all there is.
  void closed() {
    if (done_ || failed_) return;
    if (state_ != BODY) { failed_ = true; done_ = true; return; }   // cut off before the answer
    if (haveCl_ && len_ - bodyAt_ < bodyWant_) { failed_ = true; done_ = true; return; }
    done_ = true;                                          // no Content-Length: all of it is the body
  }
  bool done() const { return done_; }                       // nothing more will arrive
  bool failed() const { return failed_; }                   // cut off, too big, or not an HTTP answer
  bool complete() const { return done_ && !failed_; }
  int  code() const { return code_; }                       // the HTTP status; 0 when never parsed
  const char* body() const { return state_ == BODY ? reinterpret_cast<const char*>(buf_ + bodyAt_) : ""; }
  size_t bodyLen() const { return state_ == BODY ? len_ - bodyAt_ : 0; }

 private:
  enum State { STATUS, HEADERS, BODY };
  // One complete line, without its "\n" (and its "\r"), buf_[lineStart_..end).
  void parseLine(size_t end) {
    size_t stop = end;
    if (stop > lineStart_ && buf_[stop - 1] == '\r') --stop;
    if (state_ == STATUS) {
      if (stop - lineStart_ < 8 || memcmp(buf_ + lineStart_, "HTTP/", 5) != 0) { failed_ = true; return; }
      size_t j = lineStart_ + 5;
      while (j < stop && buf_[j] != ' ') ++j;               // the version
      if (j >= stop) { failed_ = true; return; }
      ++j;
      int code = 0;
      int digits = 0;
      while (j < stop && buf_[j] >= '0' && buf_[j] <= '9') {
        code = code * 10 + (buf_[j] - '0');
        if (code > 999) { failed_ = true; return; }
        ++j;
        ++digits;
      }
      if (digits != 3 || code < 100) { failed_ = true; return; }
      code_ = code;
      state_ = HEADERS;
    } else if (state_ == HEADERS) {
      if (stop == lineStart_) { state_ = BODY; bodyAt_ = end + 1; lineStart_ = end + 1; return; }   // the blank line
      size_t j = lineStart_;
      while (j < stop && (buf_[j] == ' ' || buf_[j] == '\t')) ++j;
      static const char KEY[] = "content-length";
      size_t k = 0;
      while (k < sizeof(KEY) - 1 && j + k < stop) {
        char c = buf_[j + k];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (c != KEY[k]) break;
        ++k;
      }
      if (k == sizeof(KEY) - 1) {
        j += k;
        while (j < stop && (buf_[j] == ' ' || buf_[j] == '\t')) ++j;
        if (j < stop && buf_[j] == ':') {
          ++j;
          while (j < stop && (buf_[j] == ' ' || buf_[j] == '\t')) ++j;
          uint64_t v = 0;
          bool any = false;
          while (j < stop && buf_[j] >= '0' && buf_[j] <= '9') {
            if (v < (1ULL << 31)) v = v * 10 + static_cast<uint64_t>(buf_[j] - '0');   // clamped: past any real answer
            ++j;
            any = true;
          }
          if (any) { haveCl_ = true; bodyWant_ = static_cast<size_t>(v); }
        }
      }
    }
    lineStart_ = end + 1;
  }
  uint8_t* buf_ = nullptr;
  size_t   cap_ = 0, len_ = 0, lineStart_ = 0, bodyAt_ = 0, bodyWant_ = 0;
  bool     haveCl_ = false, done_ = false, failed_ = false;
  int      code_ = 0;
  State    state_ = STATUS;
};

// The receiver's confirmation of an upload: HTTP 200 and a body of "OK
// <bytes> <crc32, hex>" with exactly the size and CRC expected. Anything
// else - another status, a cut-off or extra-long number, a wrong value, no
// answer - is not a confirmation. (The sscanf this replaces let a number too
// big for the chip's 32-bit long wrap around and confirm the wrong copy;
// this refuses it.) Trailing text after the CRC is allowed, as before.
static inline bool uploadAnswerOk(int code, const char* reply, size_t replyLen,
                                  size_t wantBytes, uint32_t wantCrc) {
  if (code != 200 || !reply) return false;
  size_t i = 0;
  if (replyLen < 3 || reply[0] != 'O' || reply[1] != 'K') return false;
  i = 2;
  auto skipSpace = [&] { while (i < replyLen && (reply[i] == ' ' || reply[i] == '\t' ||
                                                 reply[i] == '\r' || reply[i] == '\n')) ++i; };
  skipSpace();
  uint64_t bytes = 0;
  int digits = 0;
  while (i < replyLen && reply[i] >= '0' && reply[i] <= '9') {
    if (bytes < (1ULL << 32)) bytes = bytes * 10 + static_cast<uint64_t>(reply[i] - '0');  // clamped
    ++i;
    ++digits;
  }
  if (!digits || bytes > static_cast<uint64_t>(SIZE_MAX)) return false;   // no number, or past any real size
  skipSpace();
  uint32_t crc = 0;
  digits = 0;
  while (i < replyLen) {
    const char c = reply[i];
    uint32_t d;
    if (c >= '0' && c <= '9') d = static_cast<uint32_t>(c - '0');
    else if (c >= 'a' && c <= 'f') d = static_cast<uint32_t>(c - 'a' + 10);
    else if (c >= 'A' && c <= 'F') d = static_cast<uint32_t>(c - 'A' + 10);
    else break;
    crc = crc * 16 + d;
    ++i;
    ++digits;
    if (digits > 8) return false;                    // past a CRC-32: not the copy expected
  }
  if (!digits) return false;
  return static_cast<size_t>(bytes) == wantBytes && crc == wantCrc;
}

// ---------------------------------------------------------------------------
// How far a record sent in pieces may be noted as sent
// ---------------------------------------------------------------------------

// The full record goes up in whole-block pieces, and (in the two-connection
// upload) more than one piece can be in flight at once. A piece confirmed
// after a gap must not be counted: noting past an unconfirmed piece would
// resume past it and lose it for good. Only the run of confirmed pieces from
// the first unconfirmed one may be noted - so with piece 2 confirmed and
// piece 1 not, nothing past piece 1's start is noted, and piece 2 goes again
// after the cut (the receiver keeps one of each stay).
//
// confirmed[i]: piece i (the pieces cover the record in order) was confirmed.
// Returns how many pieces in a row, from the first, were confirmed.
static inline size_t uploadRunConfirmed(const bool* confirmed, size_t count) {
  size_t n = 0;
  while (n < count && confirmed[n]) ++n;
  return n;
}

// The same rule as a byte offset: pieceEnd[i] is the offset just past piece i
// (the pieces cover [from, size) in order). Returns the offset progress may be
// noted up to: the end of the first run of confirmed pieces, or `from` when
// the first piece is not confirmed.
static inline size_t uploadGapSafe(const bool* confirmed, size_t count,
                                   const size_t* pieceEnd, size_t from) {
  const size_t run = uploadRunConfirmed(confirmed, count);
  return run ? pieceEnd[run - 1] : from;
}