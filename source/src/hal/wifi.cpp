// hal::Wifi for the game loader (ASSETS_REMOTE builds): joins the strongest
// AP of the SSID, one HTTP GET over BSD sockets (lwIP on the devices). The
// radio is the backend's (wifi_radio.h); this file owns which AP to join.
//
// Several APs may share the SSID (mesh). Join order:
//
//   begin()  remembered AP? ── yes ──> join it (connects while the loader
//                │                     erases flash)
//                no
//   up()     poll link() ── UP ──────> remember the AP, done
//                │
//              FAILED / nothing joined yet
//                │   (remembered AP: forget it)
//                v
//            next AP of the scan list, strongest first; list used up or
//            empty: scan again
//
// The remembered AP lives in RAM until reboot: later joins skip the scan.
#if defined(ASSETS_REMOTE) && (defined(HAL_ESP) || defined(HAL_RP2350) || defined(HAL_HOST))
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
// before lwIP: its POSIX names (read, write) are macros
#include "hal.h"
#include "wifi.h"
#ifdef HAL_HOST
#include <errno.h>  // lwIP builds: errno and its values from lwIP, not the libc's
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#else
#include <lwip/netdb.h>
#include <lwip/sockets.h>
#endif

namespace hal {
namespace {

const uint32_t SCAN_MAX = 8;            // APs kept per scan, the strongest
const uint32_t LINK_POLL_MS = 20;
const uint32_t RESCAN_PAUSE_MS = 1000;  // no AP of the SSID seen: before the next scan
const uint16_t HTTP_DEFAULT_PORT = 80;
const uint32_t RECV_TIMEOUT_S = 5;
const uint32_t CONNECT_TCP_TIMEOUT_S = 5;

const char *joinSsid;
const char *joinPass;
bool started;
uint32_t connectStart;
uint32_t joins;

// last AP that came up, kept across begin()/down()
WifiRadio::Ap remembered;
bool haveRemembered;

WifiRadio::Ap candidates[SCAN_MAX];  // last scan, strongest first
uint32_t candidateCount;
uint32_t nextCandidate;

WifiRadio::Ap joined;  // AP of the running join
bool joining;          // join() accepted, result pending in link()
bool joinedRemembered;

void logAp(const char *what, const WifiRadio::Ap &ap) {
  printf("wifi: %s %02x:%02x:%02x:%02x:%02x:%02x, channel %u, rssi %d\n", what, ap.bssid[0], ap.bssid[1],
         ap.bssid[2], ap.bssid[3], ap.bssid[4], ap.bssid[5], ap.channel, ap.rssi);
}

void joinAp(const WifiRadio::Ap &ap, const char *what) {
  logAp(what, ap);
  joined = ap;
  joins++;
  joining = WifiRadio::join(joinSsid, joinPass, ap);
}

// strongest first; at most SCAN_MAX entries
void sortByRssi(WifiRadio::Ap *list, uint32_t count) {
  for (uint32_t i = 1; i < count; i++) {
    const WifiRadio::Ap ap = list[i];
    uint32_t j = i;
    while (j > 0 && list[j - 1].rssi < ap.rssi) {
      list[j] = list[j - 1];
      j--;
    }
    list[j] = ap;
  }
}

void rescan() {
  candidateCount = WifiRadio::scan(joinSsid, candidates, SCAN_MAX);
  sortByRssi(candidates, candidateCount);
  nextCandidate = 0;
  printf("wifi: scan found %u APs of %s\n", (unsigned)candidateCount, joinSsid);
  for (uint32_t i = 0; i < candidateCount; i++) {
    logAp(" ", candidates[i]);
  }
}

// the running join failed, or none runs yet
void joinNext() {
  // a remembered AP that fails is gone or bad: scan instead next time too
  if (joinedRemembered) {
    logAp("forget", remembered);
    haveRemembered = false;
    joinedRemembered = false;
  }
  joining = false;

  if (nextCandidate == candidateCount) {
    rescan();
  }
  if (!candidateCount) {
    sleepMs(RESCAN_PAUSE_MS);
    return;
  }
  joinAp(candidates[nextCandidate++], "join");
}

// Blocking connect() retries SYN/ARP for 18 s or more when the host is
// unreachable, freezing the loop: connect non-blocking, wait at most
// CONNECT_TCP_TIMEOUT_S.
bool connectTimeout(int s, const sockaddr_in &addr) {
  const int flags = fcntl(s, F_GETFL, 0);
  fcntl(s, F_SETFL, flags | O_NONBLOCK);
  if (connect(s, (const sockaddr *)&addr, sizeof(addr)) && errno != EINPROGRESS) {
    return false;
  }

  fd_set writable;
  FD_ZERO(&writable);
  FD_SET(s, &writable);
  timeval timeout = {CONNECT_TCP_TIMEOUT_S, 0};
  if (select(s + 1, nullptr, &writable, nullptr, &timeout) != 1) {
    return false;
  }

  int err = 0;
  socklen_t len = sizeof(err);
  getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len);
  fcntl(s, F_SETFL, flags);
  return err == 0;
}

// host: a dotted IP, else a name for the DNS server DHCP handed out
bool resolve(const char *host, in_addr *out) {
  if (inet_aton(host, out)) {
    return true;
  }

  addrinfo hints;
  memset(&hints, 0, sizeof(hints));
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo *res = nullptr;
  if (getaddrinfo(host, nullptr, &hints, &res) != 0 || !res) {
    printf("wifi: cannot resolve %s\n", host);
    return false;
  }
  *out = ((const sockaddr_in *)res->ai_addr)->sin_addr;
  freeaddrinfo(res);
  return true;
}

} // namespace

bool Wifi::begin(const char *ssid, const char *pass, uint8_t *heap, uint32_t heapBytes) {
  joinSsid = ssid;
  joinPass = pass;
  joins = 0;
  joining = false;
  joinedRemembered = false;
  candidateCount = 0;
  nextCandidate = 0;
  connectStart = millis();

  started = WifiRadio::start(heap, heapBytes);
  if (started && haveRemembered) {
    joinedRemembered = true;
    joinAp(remembered, "join remembered");
  }
  return started;
}

bool Wifi::up(uint32_t timeoutMs) {
  if (!started) {
    return false;
  }

  while (millis() - connectStart < timeoutMs) {
    const WifiRadio::Link link = joining ? WifiRadio::link() : WifiRadio::Link::FAILED;
    if (link == WifiRadio::Link::UP) {
      remembered = joined;
      haveRemembered = true;
      joinedRemembered = false;
      printf("wifi: connected %u ms after begin, %u joins\n", (unsigned)(millis() - connectStart),
             (unsigned)joins);
      return true;
    }

    if (link == WifiRadio::Link::FAILED) {
      joinNext();
    }
    sleepMs(LINK_POLL_MS);
  }
  printf("wifi: connect timeout, %u joins\n", (unsigned)joins);
  return false;
}

// url: http://host[:port]/path, host an IP or a DNS name
bool Wifi::get(const char *url, uint8_t *buf, uint32_t bufBytes, Receive receive, void *ctx) {
  static const char PREFIX[] = "http://";
  if (strncmp(url, PREFIX, sizeof(PREFIX) - 1)) {
    printf("wifi: bad url %s\n", url);
    return false;
  }
  char host[64];
  const char *h = url + sizeof(PREFIX) - 1;
  const char *slash = strchr(h, '/');
  const char *path = slash ? slash : "/";
  const size_t hostLen = slash ? slash - h : strlen(h);
  snprintf(host, sizeof(host), "%.*s", (int)hostLen, h);
  uint16_t port = HTTP_DEFAULT_PORT;
  char *colon = strchr(host, ':');
  if (colon) {
    *colon = 0;
    port = atoi(colon + 1);
  }

  sockaddr_in addr = {};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  if (!resolve(host, &addr.sin_addr)) {
    return false;
  }

  const int s = socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0 || !connectTimeout(s, addr)) {
    printf("wifi: tcp connect failed, errno %d\n", errno);
    if (s >= 0) {
      close(s);
    }
    return false;
  }

  // a stalled server ends the download instead of hanging the loader
  const timeval timeout = {RECV_TIMEOUT_S, 0};
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));

  char req[160];
  const int n = snprintf(req, sizeof(req), "GET %s HTTP/1.0\r\nHost: %s\r\n\r\n", path, host);
  send(s, req, n, 0);

  int r;
  while ((r = recv(s, buf, bufBytes, 0)) > 0 && receive(ctx, buf, r)) {
  }
  close(s);
  return true;
}

void Wifi::down() {
  started = false;
  joining = false;
  WifiRadio::stop();
}

} // namespace hal
#endif
