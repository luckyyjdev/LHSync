#include "pico_daemon.h"

#include <android/log.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/system_properties.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "link_lines.h"
#include "peers.h"
#include "pxr_capture.h"

namespace pico_lhsync {

namespace {

constexpr const char *kTag = "LHSync-Pico";
constexpr int kMaxClients = 4;
constexpr size_t kOutCap = 8u << 20;
constexpr double kSilentS = 15.0;
constexpr double kIdleStopS = 5.0;
constexpr double kRetryS = 5.0;
constexpr double kPeersEveryS = 1.0;

double MonoSec() {
  struct timespec t{};
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

int64_t MonoNs() {
  struct timespec t{};
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (int64_t)t.tv_sec * 1000000000ll + t.tv_nsec;
}

std::string Prop(const char *key) {
  char b[PROP_VALUE_MAX] = {};
  __system_property_get(key, b);
  return std::string(b);
}

bool IsOnLink(uint32_t addr_be) {
  // Allow loopback (127.0.0.0/8) for adb forward testing as well as all active local subnets.
  if ((ntohl(addr_be) >> 24) == 127) return true;
  struct pr_net nets[PR_MAX_NETS];
  int n = pr_interfaces(nets, PR_MAX_NETS, 0);
  return pr_on_link(addr_be, nets, n) != 0;
}

std::string LocalIpv4() {
  struct pr_net nets[PR_MAX_NETS];
  int n = pr_interfaces(nets, PR_MAX_NETS, 0);
  for (int i = 0; i < n; i++) {
    uint32_t h = ntohl(nets[i].addr);
    if ((h >> 24) == 127) continue;
    char ip[INET_ADDRSTRLEN] = {};
    struct in_addr ia{};
    ia.s_addr = nets[i].addr;
    if (inet_ntop(AF_INET, &ia, ip, sizeof ip)) return std::string(ip);
  }
  return "";
}

std::string JsonEscape(const std::string &s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (unsigned char c : s) {
    if (c == '"' || c == '\\') {
      out.push_back('\\');
      out.push_back((char)c);
    } else if (c >= 0x20) {
      out.push_back((char)c);
    } else {
      out.push_back(' ');
    }
  }
  return out;
}

struct Client {
  int fd = -1;
  std::vector<char> out;
  char in[1024] = {};
  size_t ilen = 0;
  double last_rx = 0;
};

struct DaemonState {
  std::mutex lifecycle_mu;
  std::thread server_thread;
  std::atomic<bool> running{false};
  std::atomic<bool> stop_req{false};
  std::atomic<bool> test_capture{false};

  std::mutex status_mu;
  std::string files_dir;
  std::string serial;
  std::string model = "PICO_Space_Pro";
  std::string fw;
  std::string codename = "swan";
  std::string last_error;
  bool calibrated = false;
  int clients = 0;

  CaptureStats stats;
};

DaemonState &State() {
  static DaemonState s;
  return s;
}

void SetError(const std::string &err) {
  DaemonState &st = State();
  std::lock_guard<std::mutex> g(st.status_mu);
  st.last_error = err;
}

int ListenTcp() {
  int s = socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0) return -1;
  int on = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
  struct sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(LL_TCP_PORT);
  a.sin_addr.s_addr = htonl(INADDR_ANY);
  if (bind(s, (struct sockaddr *)&a, sizeof a) != 0 || listen(s, kMaxClients) != 0) {
    close(s);
    return -1;
  }
  fcntl(s, F_SETFL, O_NONBLOCK);
  return s;
}

int ListenUdp() {
  int s = socket(AF_INET, SOCK_DGRAM, 0);
  if (s < 0) return -1;
  int on = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
  struct sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(LL_UDP_PORT);
  a.sin_addr.s_addr = htonl(INADDR_ANY);
  if (bind(s, (struct sockaddr *)&a, sizeof a) != 0) {
    close(s);
    return -1;
  }
  fcntl(s, F_SETFL, O_NONBLOCK);
  return s;
}

void RunServerLoop() {
  signal(SIGPIPE, SIG_IGN);
  DaemonState &st = State();

  std::string files_dir, serial, model, fw, codename;
  {
    std::lock_guard<std::mutex> g(st.status_mu);
    files_dir = st.files_dir;
    serial = st.serial;
    model = st.model;
    fw = st.fw;
    codename = st.codename;
  }

  // Query calibration once on start (and retry later if initial query fails).
  CalibrationData cal;
  if (QueryPicoCalibration(files_dir, cal)) {
    std::lock_guard<std::mutex> g(st.status_mu);
    st.calibrated = true;
    st.last_error.clear();
  } else {
    __android_log_print(ANDROID_LOG_WARN, kTag, "Initial calibration failed: %s", cal.error.c_str());
    SetError(cal.error);
  }

  int ts = ListenTcp();
  int us = ListenUdp();
  if (ts < 0 || us < 0) {
    if (ts >= 0) close(ts);
    if (us >= 0) close(us);
    SetError("ports 47280/47281 already in use");
    st.running.store(false);
    return;
  }

  std::string mod_ver = std::string("v") + LHSYNC_PART_VERSION;
  struct ll_identity ident{};
  ident.serial = serial.c_str();
  ident.model = model.c_str();
  ident.fw = fw.c_str();
  ident.module = mod_ver.c_str();
  ident.part = LHSYNC_PART_VERSION;
  ident.codename = codename.c_str();
  ident.update = 0;

  __android_log_print(ANDROID_LOG_INFO, kTag, "lhsync-pico %s listening: serial=%s model=%s codename=%s TCP=%d UDP=%d",
                      LHSYNC_PART_VERSION, ident.serial, ident.model, ident.codename, LL_TCP_PORT, LL_UDP_PORT);

  std::vector<Client> clients;
  auto update_client_count = [&]() {
    std::lock_guard<std::mutex> g(st.status_mu);
    st.clients = (int)clients.size();
  };

  auto close_client = [&](size_t idx) {
    if (clients[idx].fd >= 0) close(clients[idx].fd);
    clients.erase(clients.begin() + (ptrdiff_t)idx);
    update_client_count();
  };

  auto queue_bytes = [&](Client &c, const char *d, size_t n) -> bool {
    if (c.out.size() + n > kOutCap) return false;
    c.out.insert(c.out.end(), d, d + n);
    return true;
  };

  auto flush_client = [&](size_t idx) {
    Client &c = clients[idx];
    while (!c.out.empty()) {
      ssize_t n = send(c.fd, c.out.data(), c.out.size(), MSG_DONTWAIT | MSG_NOSIGNAL);
      if (n <= 0) break;
      c.out.erase(c.out.begin(), c.out.begin() + n);
    }
  };

  auto broadcast = [&](const char *d, size_t n) {
    for (size_t i = clients.size(); i > 0; i--) {
      if (!queue_bytes(clients[i - 1], d, n)) {
        __android_log_print(ANDROID_LOG_WARN, kTag, "client %zu output overflow, disconnecting", i - 1);
        close_client(i - 1);
      }
    }
  };

  auto send_hello_and_cal = [&](Client &c) -> bool {
    char h[720];
    int n = ll_hello(h, sizeof h, &ident, -1, nullptr);
    if (n < 0 || !queue_bytes(c, h, (size_t)n)) return false;

    if (!cal.valid && QueryPicoCalibration(files_dir, cal)) {
      std::lock_guard<std::mutex> g(st.status_mu);
      st.calibrated = true;
      st.last_error.clear();
    }
    if (!cal.valid) {
      std::string em = "calibration_failed " + (cal.error.empty() ? "unavailable" : cal.error);
      int k = ll_message(h, sizeof h, 'E', em.c_str());
      return k > 0 && queue_bytes(c, h, (size_t)k);
    }
    int k = ll_calibration(h, sizeof h, cal.lhsync_rig_json.size(), "pico_swan.json");
    if (k < 0) return false;
    return queue_bytes(c, h, (size_t)k) && queue_bytes(c, cal.lhsync_rig_json.data(), cal.lhsync_rig_json.size());
  };

  // Capture worker thread + non-blocking pipe to wake poll() on new F/T/I/E lines.
  std::thread cap_thread;
  std::atomic<bool> cap_stop{false};
  std::atomic<bool> cap_alive{false};
  int cap_pipe[2] = {-1, -1};
  std::string pipe_buf;
  double idle_since = 0.0;
  double restart_at = 0.0;

  auto start_capture = [&]() {
    if (cap_alive.load() || cap_thread.joinable()) return;
    if (pipe(cap_pipe) != 0) {
      SetError("pipe() failed");
      return;
    }
    fcntl(cap_pipe[0], F_SETFL, O_NONBLOCK);
    cap_stop.store(false);
    cap_alive.store(true);
    int wfd = cap_pipe[1];
    cap_thread = std::thread([wfd, &cap_stop, &cap_alive, &st]() {
      auto emit = [wfd](const char *data, size_t len) {
        size_t off = 0;
        while (off < len) {
          ssize_t n = write(wfd, data + off, len - off);
          if (n <= 0) break;
          off += (size_t)n;
        }
      };
      RunPicoCapture(cap_stop, st.stats, emit, [](const std::string &err) { SetError(err); });
      close(wfd);
      cap_alive.store(false);
    });
  };

  auto stop_capture = [&]() {
    if (cap_thread.joinable()) {
      cap_stop.store(true);
      cap_thread.join();
    }
    if (cap_pipe[0] >= 0) {
      close(cap_pipe[0]);
      cap_pipe[0] = -1;
    }
    cap_pipe[1] = -1;
    pipe_buf.clear();
  };

  auto pump_capture_pipe = [&]() {
    if (cap_pipe[0] < 0) return;
    char tmp[8192];
    for (;;) {
      ssize_t n = read(cap_pipe[0], tmp, sizeof tmp);
      if (n > 0) {
        pipe_buf.append(tmp, (size_t)n);
      } else {
        break;
      }
    }
    size_t pos = 0;
    for (;;) {
      size_t nl = pipe_buf.find('\n', pos);
      if (nl == std::string::npos) break;
      const char *ln = pipe_buf.data() + pos;
      size_t len = nl - pos + 1;
      if (ll_is_record(ln, len)) {
        if (ln[0] == 'F') SetError("");
        broadcast(ln, len);
      }
      pos = nl + 1;
    }
    if (pos > 0) pipe_buf.erase(0, pos);
    if (pipe_buf.size() > 65536) pipe_buf.clear();
  };

  char peer_list[PR_MAX_PEERS * 16 + 2] = "-";
  double peers_at = -10.0;
  auto peers_str = [&](double now) -> const char * {
    if (now - peers_at >= kPeersEveryS) {
      peers_at = now;
      pr_peers(peer_list, sizeof peer_list, LL_TCP_PORT, LL_UDP_PORT);
    }
    return peer_list;
  };

  while (!st.stop_req.load()) {
    struct pollfd pf[3 + kMaxClients];
    int np = 0;
    pf[np++] = {ts, POLLIN, 0};
    pf[np++] = {us, POLLIN, 0};
    int pipe_idx = -1;
    if (cap_pipe[0] >= 0) {
      pipe_idx = np;
      pf[np++] = {cap_pipe[0], POLLIN, 0};
    }
    int c0 = np;
    for (const Client &c : clients) {
      pf[np++] = {c.fd, (short)(POLLIN | (c.out.empty() ? 0 : POLLOUT)), 0};
    }

    poll(pf, np, 100);
    double now = MonoSec();

    // 1. UDP discovery
    if (pf[1].revents & POLLIN) {
      char buf[64];
      struct sockaddr_in from{};
      socklen_t fl = sizeof from;
      ssize_t n = recvfrom(us, buf, sizeof buf - 1, 0, (struct sockaddr *)&from, &fl);
      if (n > 0 && ll_is_discovery_query(buf, (size_t)n) && from.sin_family == AF_INET &&
          IsOnLink(from.sin_addr.s_addr)) {
        char reply[512];
        int k = ll_discovery_reply(reply, sizeof reply, &ident, LL_TCP_PORT, st.stats.capturing.load() ? 1 : 0,
                                   peers_str(now));
        if (k > 0) sendto(us, reply, (size_t)k, 0, (struct sockaddr *)&from, fl);
      }
    }

    // 2. TCP accept
    if (pf[0].revents & POLLIN) {
      struct sockaddr_in from{};
      socklen_t fl = sizeof from;
      int fd = accept(ts, (struct sockaddr *)&from, &fl);
      if (fd >= 0) {
        if (from.sin_family != AF_INET || !IsOnLink(from.sin_addr.s_addr) || clients.size() >= kMaxClients) {
          close(fd);
        } else {
          int on = 1, idle = 5, intvl = 2, cnt = 3;
          setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
          setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof on);
          setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof idle);
          setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &intvl, sizeof intvl);
          setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof cnt);
          fcntl(fd, F_SETFL, O_NONBLOCK);
          Client c;
          c.fd = fd;
          c.last_rx = now;
          if (send_hello_and_cal(c)) {
            clients.push_back(std::move(c));
            update_client_count();
            __android_log_print(ANDROID_LOG_INFO, kTag, "PC client connected (%zu)", clients.size());
            if (!cap_alive.load()) restart_at = now;
          } else {
            close(fd);
          }
        }
      }
    }

    // 3. Client input
    for (int i = (int)clients.size() - 1; i >= 0; i--) {
      if (c0 + i >= np) continue;
      short re = pf[c0 + i].revents;
      if (re & (POLLERR | POLLHUP | POLLNVAL)) {
        close_client((size_t)i);
        continue;
      }
      if (re & POLLIN) {
        Client &c = clients[(size_t)i];
        ssize_t n = recv(c.fd, c.in + c.ilen, sizeof c.in - c.ilen - 1, MSG_DONTWAIT);
        if (n <= 0) {
          close_client((size_t)i);
          continue;
        }
        int64_t t_mono = MonoNs();
        c.ilen += (size_t)n;
        c.last_rx = now;
        size_t s = 0;
        for (size_t j = 0; j < c.ilen; j++) {
          if (c.in[j] != '\n') continue;
          c.in[j] = 0;
          unsigned seq = 0;
          long long pc_ns = 0;
          if (ll_parse_ping(c.in + s, &seq, &pc_ns)) {
            char pong[96];
            int k = ll_pong(pong, sizeof pong, seq, pc_ns, (long long)t_mono);
            if (k > 0) queue_bytes(c, pong, (size_t)k);
          }
          s = j + 1;
        }
        memmove(c.in, c.in + s, c.ilen - s);
        c.ilen -= s;
        if (c.ilen >= sizeof c.in - 1) c.ilen = 0;
      }
    }

    // Drop silent clients
    for (int i = (int)clients.size() - 1; i >= 0; i--) {
      if (now - clients[(size_t)i].last_rx > kSilentS) {
        __android_log_print(ANDROID_LOG_INFO, kTag, "client silent for %.0fs, disconnecting", kSilentS);
        close_client((size_t)i);
      }
    }

    // 4. Pump capture output
    if (pipe_idx >= 0 && (pf[pipe_idx].revents & (POLLIN | POLLHUP))) {
      pump_capture_pipe();
    }

    // Reap exited capture thread
    if (cap_thread.joinable() && !cap_alive.load()) {
      pump_capture_pipe();
      stop_capture();
      if (!clients.empty() || st.test_capture.load()) {
        restart_at = now + kRetryS;
      }
    }

    // Flush outputs
    for (size_t i = 0; i < clients.size(); i++) flush_client(i);

    // 5. Manage capture lifecycle
    bool want_capture = !clients.empty() || st.test_capture.load();
    if (want_capture) {
      idle_since = 0.0;
      if (!cap_thread.joinable() && (restart_at == 0.0 || now >= restart_at)) {
        restart_at = 0.0;
        start_capture();
      }
    } else {
      if (idle_since == 0.0) idle_since = now;
      restart_at = 0.0;
      if (cap_thread.joinable() && now - idle_since > kIdleStopS) {
        __android_log_print(ANDROID_LOG_INFO, kTag, "No clients for %.0fs, stopping stereo capture", kIdleStopS);
        stop_capture();
      }
    }
  }

  stop_capture();
  for (Client &c : clients)
    if (c.fd >= 0) close(c.fd);
  clients.clear();
  update_client_count();
  close(ts);
  close(us);
  st.running.store(false);
  __android_log_print(ANDROID_LOG_INFO, kTag, "lhsync-pico daemon exited");
}

}  // namespace

bool StartDaemon(const std::string &files_dir, const std::string &device_id) {
  DaemonState &st = State();
  std::lock_guard<std::mutex> lock(st.lifecycle_mu);
  if (st.running.load()) return true;
  if (st.server_thread.joinable()) st.server_thread.join();

  std::string serial = Prop("ro.serialno");
  if (serial.empty() || serial == "unknown") serial = device_id;
  if (serial.empty()) serial = "pico_swan";
  std::string fw = Prop("ro.build.display.id");
  if (fw.empty()) fw = Prop("ro.build.version.incremental");
  std::string codename = Prop("ro.product.device");
  if (codename.empty()) codename = "swan";

  // Replace spaces with underscores per LHSync link protocol.
  auto scrub = [](std::string &s) {
    for (char &c : s)
      if (c == ' ' || c == '\t') c = '_';
  };
  scrub(serial);
  scrub(fw);
  scrub(codename);

  {
    std::lock_guard<std::mutex> g(st.status_mu);
    st.files_dir = files_dir;
    st.serial = serial;
    st.model = "PICO_Space_Pro";
    st.fw = fw;
    st.codename = codename;
    st.last_error.clear();
    st.calibrated = false;
    st.clients = 0;
  }
  st.stats.capturing.store(false);
  st.stats.frames.store(0);
  st.stats.pairs.store(0);
  st.stats.spots.store(0);
  st.stats.dropped.store(0);
  st.stats.fps10.store(0);
  st.stats.last_pair_ns.store(0);

  st.stop_req.store(false);
  st.running.store(true);
  st.server_thread = std::thread(RunServerLoop);
  return true;
}

void RequestStopDaemon() {
  DaemonState &st = State();
  st.stop_req.store(true);
  st.test_capture.store(false);
}

void StopDaemon() {
  DaemonState &st = State();
  std::lock_guard<std::mutex> lock(st.lifecycle_mu);
  st.stop_req.store(true);
  st.test_capture.store(false);
  if (st.server_thread.joinable()) st.server_thread.join();
  st.running.store(false);
}

void SetTestCapture(bool enabled) { State().test_capture.store(enabled); }

std::string StatusJson() {
  DaemonState &st = State();
  std::string serial, error;
  bool calibrated = false;
  int clients = 0;
  {
    std::lock_guard<std::mutex> g(st.status_mu);
    serial = st.serial;
    error = st.last_error;
    calibrated = st.calibrated;
    clients = st.clients;
  }
  std::string ip = LocalIpv4();
  std::ostringstream ss;
  ss << "{"
     << "\"running\":" << (st.running.load() ? "true" : "false") << ","
     << "\"capturing\":" << (st.stats.capturing.load() ? "true" : "false") << ","
     << "\"testCapture\":" << (st.test_capture.load() ? "true" : "false") << ","
     << "\"calibrated\":" << (calibrated ? "true" : "false") << ","
     << "\"clients\":" << clients << ","
     << "\"pairs\":" << st.stats.pairs.load() << ","
     << "\"frames\":" << st.stats.frames.load() << ","
     << "\"spots\":" << st.stats.spots.load() << ","
     << "\"dropped\":" << st.stats.dropped.load() << ","
     << "\"fps\":" << (st.stats.fps10.load() / 10.0) << ","
     << "\"ip\":\"" << JsonEscape(ip) << "\","
     << "\"serial\":\"" << JsonEscape(serial) << "\","
     << "\"version\":\"" << LHSYNC_PART_VERSION << "\","
     << "\"error\":\"" << JsonEscape(error) << "\""
     << "}";
  return ss.str();
}

}  // namespace pico_lhsync
