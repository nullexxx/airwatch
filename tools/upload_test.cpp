// The home upload's PC-testable parts (airwatch_v2/airwatch_upload.h): the
// receiver's address, the request head, the answer read with a size limit,
// the confirmation, and the gap-safe rule for a record sent in pieces.
//   g++ -std=c++17 -O1 -Wall -Wextra -fsanitize=address,undefined -o /tmp/upload_test tools/upload_test.cpp && /tmp/upload_test
#include <cstdio>
#include <cstring>
#include <string>
#include "../airwatch_v2/airwatch_upload.h"

static int wrong = 0;
static void check(bool got, bool want, const char* what) {
  if (got != want) { ++wrong; std::printf("WRONG: %s: got %d, want %d\n", what, got, want); }
}
static void checkEq(size_t got, size_t want, const char* what) {
  if (got != want) { ++wrong; std::printf("WRONG: %s: got %zu, want %zu\n", what, got, want); }
}
static void checkStr(const std::string& got, const std::string& want, const char* what) {
  if (got != want) { ++wrong; std::printf("WRONG: %s:\n  got  \"%s\"\n  want \"%s\"\n", what, got.c_str(), want.c_str()); }
}

// Feeds an answer in chunks of `step` bytes and ends the connection, then
// says whether the read completed.
static bool replyFeed(const char* answer, size_t step, UploadReply& r, uint8_t* buf, size_t cap) {
  r.begin(buf, cap);
  const size_t n = strlen(answer);
  for (size_t i = 0; i < n; i += step)
    r.feed(reinterpret_cast<const uint8_t*>(answer + i), (n - i < step) ? n - i : step);
  r.closed();
  return r.complete();
}

int main() {
  // ---- the receiver's address ----
  {
    char host[64], target[160];
    uint16_t port = 0;
    check(uploadSplitHttpUrl("http://192.168.1.50:8077/upload?kind=marks&drive=5", host, sizeof(host), port, target, sizeof(target)),
          true, "the address with a port");
    checkStr(host, "192.168.1.50", "  its host");
    checkEq(port, 8077, "  its port");
    checkStr(target, "/upload?kind=marks&drive=5", "  its target");
    check(uploadSplitHttpUrl("http://receiver.local/upload", host, sizeof(host), port, target, sizeof(target)), true, "a name, no port");
    checkStr(host, "receiver.local", "  the name");
    checkEq(port, 80, "  port 80 when none is given");
    checkStr(target, "/upload", "  its target");
    check(uploadSplitHttpUrl("http://10.0.0.1", host, sizeof(host), port, target, sizeof(target)), true, "no path at all");
    checkStr(target, "/", "  the target is \"/\"");
    check(uploadSplitHttpUrl("http://10.0.0.1:80/", host, sizeof(host), port, target, sizeof(target)), true, "port 80 given");
    checkEq(port, 80, "  ... as 80");
    check(uploadSplitHttpUrl("http://host:65535/x", host, sizeof(host), port, target, sizeof(target)), true, "the highest port");
    checkEq(port, 65535, "  ... taken");
    check(uploadSplitHttpUrl("http://host/a/b?x=1&y=2#z", host, sizeof(host), port, target, sizeof(target)), true, "a long target");
    checkStr(target, "/a/b?x=1&y=2#z", "  ... whole");
    // refused
    check(uploadSplitHttpUrl("https://10.0.0.1/upload", host, sizeof(host), port, target, sizeof(target)), false, "https is not taken here");
    check(uploadSplitHttpUrl("HTTP://10.0.0.1/upload", host, sizeof(host), port, target, sizeof(target)), false, "not lowercase");
    check(uploadSplitHttpUrl("ftp://10.0.0.1/upload", host, sizeof(host), port, target, sizeof(target)), false, "not http");
    check(uploadSplitHttpUrl("10.0.0.1/upload", host, sizeof(host), port, target, sizeof(target)), false, "no scheme");
    check(uploadSplitHttpUrl("http:///upload", host, sizeof(host), port, target, sizeof(target)), false, "no host");
    check(uploadSplitHttpUrl("http://host:0/upload", host, sizeof(host), port, target, sizeof(target)), false, "port 0");
    check(uploadSplitHttpUrl("http://host:99999/upload", host, sizeof(host), port, target, sizeof(target)), false, "port past 65535");
    check(uploadSplitHttpUrl("http://host:/upload", host, sizeof(host), port, target, sizeof(target)), false, "no port digits");
    check(uploadSplitHttpUrl("http://host:x/upload", host, sizeof(host), port, target, sizeof(target)), false, "not digits");
    check(uploadSplitHttpUrl("http://host?x=1", host, sizeof(host), port, target, sizeof(target)), false, "a query but no path");
    check(uploadSplitHttpUrl(nullptr, host, sizeof(host), port, target, sizeof(target)), false, "no address at all");
    // buffers that do not fit: refused, never truncated
    check(uploadSplitHttpUrl("http://192.168.1.50:8077/upload", host, 4, port, target, sizeof(target)), false, "host buffer too small");
    check(uploadSplitHttpUrl("http://192.168.1.50:8077/upload", host, sizeof(host), port, target, 7), false, "target buffer too small");
    checkStr(host, "192.168.1.50", "  the refused one left the host whole (it fit)");
  }

  // ---- the request head ----
  {
    char head[512];
    const size_t n = uploadRequestHead(head, sizeof(head), "192.168.1.50", 8077, "/upload?kind=marks&drive=5",
                                       "example-token", nullptr, 12345);
    checkStr(head,
             "POST /upload?kind=marks&drive=5 HTTP/1.1\r\n"
             "Host: 192.168.1.50:8077\r\n"
             "Content-Type: text/plain; charset=utf-8\r\n"
             "X-AirWatch-Token: example-token\r\n"
             "Content-Length: 12345\r\n"
             "Connection: close\r\n"
             "\r\n",
             "the head, no encoding");
    checkEq(n, strlen(head), "  its length is what it says");
    const size_t nz = uploadRequestHead(head, sizeof(head), "receiver.local", 80, "/upload",
                                        "t", "zblocks", 131072);
    checkStr(head,
             "POST /upload HTTP/1.1\r\n"
             "Host: receiver.local\r\n"
             "Content-Type: text/plain; charset=utf-8\r\n"
             "X-AirWatch-Token: t\r\n"
             "X-AirWatch-Encoding: zblocks\r\n"
             "Content-Length: 131072\r\n"
             "Connection: close\r\n"
             "\r\n",
             "the head with zblocks, port 80 left out of Host");
    checkEq(nz, strlen(head), "  ... and its length");
    // a body past 32 bits is written out whole (a PC is 64-bit; the board's is not, but the writer must not lie)
    const size_t big = uploadRequestHead(head, sizeof(head), "h", 8077, "/u", "t", "zlib", 4294967296ULL + 1);
    check(big > 0 && strstr(head, "Content-Length: 4294967297\r\n") != nullptr, true, "a 64-bit Content-Length");
    // refused: does not fit, or a value that would end the head early
    checkEq(uploadRequestHead(head, 32, "192.168.1.50", 8077, "/upload?kind=marks&drive=5", "example-token", nullptr, 1), 0,
            "a head that does not fit");
    checkEq(uploadRequestHead(head, sizeof(head), "ho\nst", 8077, "/u", "t", nullptr, 1), 0, "a host with a line break");
    checkEq(uploadRequestHead(head, sizeof(head), "h", 8077, "/u\r\nX-Evil: 1", "t", nullptr, 1), 0, "a target with a line break");
    checkEq(uploadRequestHead(head, sizeof(head), "h", 8077, "/u", "tok\r\nen\r\nX-Evil: 1", nullptr, 1), 0, "a token with a line break");
    checkEq(uploadRequestHead(head, sizeof(head), "h", 8077, "/u", "t", "zlib\r\nX-Evil: 1", 1), 0, "an encoding with a line break");
    checkEq(uploadRequestHead(nullptr, 16, "h", 80, "/u", "t", nullptr, 1), 0, "no buffer at all");
  }

  // ---- the answer, read with a size limit ----
  {
    uint8_t buf[256];
    const char* ok = "HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: 17\r\nConnection: close\r\n\r\nOK 12345 1ab2c3d4";
    {
      UploadReply r;
      check(replyFeed(ok, 4096, r, buf, sizeof(buf)), true, "the whole answer at once");
      checkEq(r.code(), 200, "  its status");
      checkStr(r.body(), "OK 12345 1ab2c3d4", "  its body");
      checkEq(r.bodyLen(), 17, "  ... its whole 17 bytes");
    }
    const char* ok17 = "HTTP/1.1 200 OK\r\nContent-Length: 17\r\n\r\nOK 12345 1ab2c3d4";
    for (size_t step = 1; step <= 64; step *= 4) {
      UploadReply r;
      check(replyFeed(ok17, step, r, buf, sizeof(buf)), true, "the answer in chunks");
      checkEq(r.code(), 200, "  its status");
      checkStr(r.body(), "OK 12345 1ab2c3d4", "  its body");
      checkEq(r.bodyLen(), 17, "  ... whole");
    }
    // split so a chunk ends mid-status-line and mid-header
    {
      UploadReply r;
      r.begin(buf, sizeof(buf));
      const char* parts[] = {"HTTP/1", ".1 200 OK\r\nContent", "-Length: 17\r\n", "\r\nOK 12", "345 1ab2c3", "d4"};
      for (const char* p : parts) r.feed(reinterpret_cast<const uint8_t*>(p), strlen(p));
      r.closed();
      check(r.complete(), true, "the answer split anywhere");
      checkEq(r.code(), 200, "  its status");
      checkStr(r.body(), "OK 12345 1ab2c3d4", "  its body");
    }
    // no Content-Length: everything before the close is the body
    {
      UploadReply r;
      check(replyFeed("HTTP/1.0 200 OK\r\n\r\nOK 7 ff", 3, r, buf, sizeof(buf)), true, "an answer with no Content-Length");
      checkStr(r.body(), "OK 7 ff", "  ... all of it is the body");
    }
    // cut off
    {
      UploadReply r;
      replyFeed("HTTP/1.1 200 OK\r\nContent-Length: 17\r\n\r\nOK 12345 1ab2c3", 7, r, buf, sizeof(buf));
      check(r.failed(), true, "the body cut off mid-answer");
      check(r.complete(), false, "  ... not complete");
    }
    {
      UploadReply r;
      replyFeed("HTTP/1.1 200 OK\r\nContent-Len", 5, r, buf, sizeof(buf));
      check(r.failed(), true, "cut off inside the headers");
    }
    {
      UploadReply r;
      replyFeed("HTTP/1.1 200", 4, r, buf, sizeof(buf));
      check(r.failed(), true, "cut off inside the status line");
    }
    // not an HTTP answer at all
    {
      UploadReply r;
      replyFeed("GARBAGE\r\n\r\nhello", 3, r, buf, sizeof(buf));
      check(r.failed(), true, "no status line");
      checkEq(r.code(), 0, "  ... no status");
    }
    {
      UploadReply r;
      replyFeed("HTTP/1.1 20 OK\r\n\r\nx", 2, r, buf, sizeof(buf));
      check(r.failed(), true, "a status that is not three digits");
    }
    // past the limit
    {
      UploadReply r;
      replyFeed(ok17, 4096, r, buf, 24);            // 24-byte buffer: the answer is longer
      check(r.failed(), true, "an answer past the buffer");
      check(r.complete(), false, "  ... not complete");
      // feeding after the failure does nothing more
      check(r.feed(reinterpret_cast<const uint8_t*>("x"), 1), false, "  ... and stays failed");
    }
    {
      UploadReply r;
      r.begin(buf, sizeof(buf));
      const std::string flood(600, 'x');            // no status line, never stops
      check(r.feed(reinterpret_cast<const uint8_t*>(flood.c_str()), flood.size()), false, "a flood past the buffer fails");
      check(r.failed(), true, "  ... failed");
    }
    // a status the board must not take for 200
    {
      UploadReply r;
      check(replyFeed("HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\n\r\nnot found", 5, r, buf, sizeof(buf)), true, "a 404 reads fine");
      checkEq(r.code(), 404, "  ... as a 404");
      check(uploadAnswerOk(r.code(), r.body(), r.bodyLen(), 9, 0), false, "  ... and is not a confirmation");
    }
  }

  // ---- the confirmation ----
  {
    const uint32_t crc = 0x1ab2c3d4;
    check(uploadAnswerOk(200, "OK 12345 1ab2c3d4", 17, 12345, crc), true, "the answer the receiver gives");
    check(uploadAnswerOk(200, "OK 12345 1AB2C3D4", 17, 12345, crc), true, "hex in upper case");
    check(uploadAnswerOk(200, "OK  12345  1ab2c3d4  ", 20, 12345, crc), true, "extra spaces and trailing text, as sscanf allowed");
    check(uploadAnswerOk(200, "OK 12345 1ab2c3d4\n", 18, 12345, crc), true, "a line ending");
    check(uploadAnswerOk(200, "OK 12345 1ab2c3d5", 17, 12345, crc), false, "a wrong CRC");
    check(uploadAnswerOk(200, "OK 12346 1ab2c3d4", 17, 12345, crc), false, "a wrong size");
    check(uploadAnswerOk(200, "OK 123456 1ab2c3d4", 18, 12345, crc), false, "a size too big");
    check(uploadAnswerOk(200, "OK 12345 1ab2c3d", 16, 12345, crc), false, "a CRC cut short");
    check(uploadAnswerOk(200, "OK 12345", 8, 12345, crc), false, "no CRC at all");
    check(uploadAnswerOk(200, "OK abcdef 1ab2c3d4", 18, 12345, crc), false, "no size");
    check(uploadAnswerOk(200, "OK 99999999999999999999 1ab2c3d4", 32, 12345, crc), false, "a size with no end (it used to wrap)");
    check(uploadAnswerOk(200, "OK 4294967296 1ab2c3d4", 20, 12345, crc), false, "a size past 32 bits");
    check(uploadAnswerOk(200, "OK 12345 1ab2c3d45", 18, 12345, crc), false, "a CRC past 32 bits");
    check(uploadAnswerOk(200, "OK 0 0", 6, 0, 0), true, "an empty file: 0 bytes, CRC 0");
    check(uploadAnswerOk(200, "", 0, 12345, crc), false, "no answer at all");
    check(uploadAnswerOk(200, nullptr, 0, 12345, crc), false, "... not even a pointer");
    check(uploadAnswerOk(500, "OK 12345 1ab2c3d4", 17, 12345, crc), false, "not a 200");
    check(uploadAnswerOk(0, "OK 12345 1ab2c3d4", 17, 12345, crc), false, "no status at all");
  }

  // ---- the gap-safe rule: gaps in every order ----
  {
    constexpr size_t N = 4;
    const size_t from = 1000;                       // where the record stands (a resumed one)
    const size_t ends[N] = {from + 100, from + 250, from + 400, from + 520};
    for (uint32_t mask = 0; mask < (1u << N); ++mask) {
      bool confirmed[N];
      for (size_t i = 0; i < N; ++i) confirmed[i] = (mask >> i) & 1;
      // the run, worked out the plain way
      size_t want = 0;
      while (want < N && confirmed[want]) ++want;
      checkEq(uploadRunConfirmed(confirmed, N), want, "the run of confirmed pieces");
      const size_t wantOffset = want ? ends[want - 1] : from;
      checkEq(uploadGapSafe(confirmed, N, ends, from), wantOffset, "the offset progress may be noted up to");
      if (mask == 0b0100)
        check(uploadGapSafe(confirmed, N, ends, from) == from, true, "piece 2 confirmed, piece 1 not: nothing noted past piece 1's start");
      if (mask == 0b1111)
        check(uploadGapSafe(confirmed, N, ends, from) == ends[N - 1], true, "all confirmed: the whole way");
    }
    // resuming from a noted offset: pieces 0,1 noted, power goes, piece 2 goes
    // again after the cut and is confirmed - the record is whole.
    {
      bool confirmed[3] = {true, true, false};
      const size_t e[3] = {128 * 1024, 256 * 1024, 384 * 1024};
      const size_t noted = uploadGapSafe(confirmed, 3, e, 0);
      checkEq(noted, 256 * 1024, "two of three pieces: noted at their end");
      confirmed[2] = true;                          // ... and the third, after the cut
      checkEq(uploadGapSafe(confirmed, 3, e, noted), 384 * 1024, "the third confirmed: the whole record");
    }
    // a gap in the middle holds the note back however much was confirmed after it
    {
      bool confirmed[4] = {true, false, true, true};
      const size_t e[4] = {100, 200, 300, 400};
      checkEq(uploadGapSafe(confirmed, 4, e, 0), 100, "confirmed 0,2,3 but not 1: noted only past piece 0");
    }
    checkEq(uploadRunConfirmed(nullptr, 0), 0, "no pieces at all");
  }

  if (wrong) { std::printf("%d wrong\n", wrong); return 1; }
  std::puts("the upload's PC parts: address, head, answer with its limit, the confirmation, the gap rule - every case right");
  return 0;
}