// SPDX-License-Identifier: GPL-3.0-or-later

// A stream socket's read and write knotes stay quiet until the connect, connectx or listen
// that releases its waiting entry, so that Linux's hangup on a socket with no peer never
// reaches the guest. A socket that already has a peer never gets that call: a socketpair end
// (bsd_net's socketpair marks the first end waiting), a socket connected before this process
// watched it, one inherited across spawn. Its filters must arm from the socket's own state,
// or the guest waits for an event that never comes. A socket with no peer still stays quiet.
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "../../kernel/kevent.cpp"

namespace idroid {
uint32_t g_log_mask;
void logf(const char*, ...) {}

ThreadHost* current_thread() { return nullptr; }
bool thread_ending() { return false; }
int create_host_thread(pthread_t* t, const pthread_attr_t* attr, void* (*main)(void*), void* arg) {
  return pthread_create(t, attr, main, arg);
}

namespace shm {
bool wait(std::atomic<uint32_t>*, uint32_t, int64_t, bool*) { return false; }
}  // namespace shm

namespace commpage {
uint64_t absolute_time() { return 0; }
}  // namespace commpage

namespace darwin {
int err(int e) { return e; }
}  // namespace darwin

namespace trap {
bool icmp_poll_err_is_readable(int) { return false; }
bool necp_has_route_watch() { return false; }
void necp_route_event() {}
void necp_route_tick() {}
}  // namespace trap

namespace proc {
int32_t self_pid() { return 1; }
std::atomic<uint32_t>* events_word() { return nullptr; }
bool poll_children() { return false; }
void unwatch_exit(ExitWatch*) {}
bool event_state(int32_t, uint32_t*, uint32_t*, bool*, int32_t*, ExitWatch**) { return false; }
void post_signal(int32_t, int) {}
uint32_t signal_posts(int32_t, int) { return 0; }
void set_signal_watched(bool) {}
uint32_t watch_signal(int32_t) { return 0; }
bool watch_proc(int32_t, uint32_t*, uint32_t*, bool*, int32_t*, ExitWatch**) { return false; }
void unwatch_proc(int32_t) {}
void event_states(EventState*, int) {}
void signal_posts_all(int32_t, uint32_t (&out)[32]) {
  for (auto& n : out) n = 0;
}
}  // namespace proc

namespace threads {
void workloop_request(uint64_t, int32_t) {}
void kevent_request(bool) {}
}  // namespace threads

namespace ipc {
void set_ready_batch_hook(ReadyBatchHook) {}
uint64_t ready_hook_key(uint32_t) { return 1; }
uint64_t set_ready_hook(uint32_t, ReadyHook, uint64_t) { return 1; }
void clear_ready_hook(uint32_t, uint64_t) {}
uint64_t receive_into(uint32_t, uint64_t, uint64_t, uint32_t, uint32_t*, uint32_t*, bool*, uint64_t) {
  return 0;
}
bool peek(uint32_t, uint32_t*, uint32_t*, uint64_t) { return false; }
}  // namespace ipc

namespace kevent {
namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
  if (!ok) {
    ++g_failures;
    fprintf(stderr, "FAIL: %s\n", what);
  }
}

struct Event64 {
  uint64_t ident;
  int16_t filter;
  uint16_t flags;
  uint32_t fflags;
  int64_t data;
  uint64_t udata;
  uint64_t ext[2];
};

int kevent64_call(int kq_fd, const Event64* changes, int nchanges, Event64* out, int nevents,
                  int64_t timeout_ms) {
  int64_t ts[2] = {timeout_ms / 1000, (timeout_ms % 1000) * 1000000ll};
  uint64_t args[8] = {
      static_cast<uint64_t>(kq_fd),
      reinterpret_cast<uint64_t>(changes),
      static_cast<uint64_t>(nchanges),
      reinterpret_cast<uint64_t>(out),
      static_cast<uint64_t>(nevents),
      0,
      timeout_ms >= 0 ? reinterpret_cast<uint64_t>(ts) : 0,
      0,
  };
  trap::Ctx ctx{};
  auto r = kevent(ctx, 369, args);
  return r.err ? -r.err : static_cast<int>(r.v0);
}

int listener(sockaddr_in* addr) {
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return -1;
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  a.sin_port = 0;
  if (bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || listen(fd, 8) != 0) {
    close(fd);
    return -1;
  }
  socklen_t len = sizeof a;
  if (getsockname(fd, reinterpret_cast<sockaddr*>(&a), &len) != 0) {
    close(fd);
    return -1;
  }
  *addr = a;
  return fd;
}

// A socketpair end is waiting (bsd_net's socketpair marks it) and no connect or listen will
// ever release it. Its read filter must arm anyway, level-triggered and EV_CLEAR alike.
void socketpair_end_arms() {
  auto kr = kqueue_create();
  check(!kr.err, "socketpair: kqueue");
  if (kr.err) return;
  int kq = static_cast<int>(kr.v0);
  int sv[2];
  check(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, "socketpair: create");
  socket_waiting(sv[0]);

  Event64 read_level{static_cast<uint64_t>(sv[0]), EVFILT_READ, EV_ADD, 0, 0, 0, {}};
  check(kevent64_call(kq, &read_level, 1, nullptr, 0, 0) == 0, "socketpair: add read");
  check(write(sv[1], "hello", 5) == 5, "socketpair: peer writes");
  Event64 ev{};
  int n = kevent64_call(kq, nullptr, 0, &ev, 1, 1000);
  check(n == 1 && ev.filter == EVFILT_READ && ev.data == 5, "socketpair: level read delivered");
  char buf[16];
  check(read(sv[0], buf, sizeof buf) == 5, "socketpair: drain");

  Event64 del{static_cast<uint64_t>(sv[0]), EVFILT_READ, EV_DELETE, 0, 0, 0, {}};
  check(kevent64_call(kq, &del, 1, nullptr, 0, 0) == 0, "socketpair: delete read");
  Event64 read_edge{static_cast<uint64_t>(sv[0]), EVFILT_READ, EV_ADD | EV_CLEAR, 0, 0, 0, {}};
  check(kevent64_call(kq, &read_edge, 1, nullptr, 0, 0) == 0, "socketpair: add read EV_CLEAR");
  check(write(sv[1], "abc", 3) == 3, "socketpair: peer writes again");
  n = kevent64_call(kq, nullptr, 0, &ev, 1, 1000);
  check(n == 1 && ev.filter == EVFILT_READ && ev.data == 3, "socketpair: edge read delivered");
  check(read(sv[0], buf, sizeof buf) == 3, "socketpair: drain again");
  check(write(sv[1], "de", 2) == 2, "socketpair: peer writes a third time");
  n = kevent64_call(kq, nullptr, 0, &ev, 1, 1000);
  check(n == 1 && ev.filter == EVFILT_READ && ev.data == 2, "socketpair: edge re-fires");

  fd_closed(sv[0]);
  close(sv[0]);
  close(sv[1]);
}

// The filters exist to keep an unconnected stream socket quiet. One with no peer must still
// report nothing, and the connect that follows must arm it.
void unconnected_socket_stays_quiet() {
  auto kr = kqueue_create();
  check(!kr.err, "quiet: kqueue");
  if (kr.err) return;
  int kq = static_cast<int>(kr.v0);
  sockaddr_in addr{};
  int ls = listener(&addr);
  check(ls >= 0, "quiet: listener");
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  check(fd >= 0, "quiet: socket");
  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
  socket_waiting(fd);
  Event64 read_edge{static_cast<uint64_t>(fd), EVFILT_READ, EV_ADD | EV_CLEAR, 0, 0, 0, {}};
  Event64 write_edge{static_cast<uint64_t>(fd), EVFILT_WRITE, EV_ADD | EV_CLEAR, 0, 0, 0, {}};
  check(kevent64_call(kq, &read_edge, 1, nullptr, 0, 0) == 0, "quiet: add read");
  check(kevent64_call(kq, &write_edge, 1, nullptr, 0, 0) == 0, "quiet: add write");
  Event64 ev{};
  check(kevent64_call(kq, nullptr, 0, &ev, 2, 100) == 0, "quiet: nothing before connect");

  int rc = connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr);
  check(rc == 0 || errno == EINPROGRESS, "quiet: connect");
  socket_connecting(fd);
  int n = kevent64_call(kq, nullptr, 0, &ev, 2, 1000);
  check(n >= 1 && ev.filter == EVFILT_WRITE, "quiet: writable after connect");
  int peer = accept(ls, nullptr, nullptr);
  check(peer >= 0, "quiet: accept");
  check(write(peer, "xyz", 3) == 3, "quiet: peer writes");
  n = kevent64_call(kq, nullptr, 0, &ev, 2, 1000);
  check(n == 1 && ev.filter == EVFILT_READ && ev.data == 3, "quiet: readable after connect");
  close(peer);
  fd_closed(fd);
  close(fd);
  close(ls);
}

}  // namespace

bool waiting_socket_filters() {
  socketpair_end_arms();
  unconnected_socket_stays_quiet();
  return g_failures == 0;
}
}  // namespace kevent
}  // namespace idroid

int main() {
  alarm(30);
  if (!idroid::kevent::waiting_socket_filters()) {
    puts("keventwaitingtest: FAIL");
    return 1;
  }
  puts("keventwaitingtest: all ok");
  return 0;
}
