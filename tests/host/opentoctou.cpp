// SPDX-License-Identifier: GPL-3.0-or-later

// The container check and the open it guards, with a name in between.
//
// kernel/bsd.cpp's do_open_impl() resolves the guest path, asks sandbox::host_path_denied()
// about the resolved *string*, and then opens that same string by name. The host looks the
// name up again, so a second thread of the same app can put a symbolic link where a component
// was: the policy answers about the app's own file while the open reaches another app's, or a
// file outside the guest root. O_NOFOLLOW keeps the last component out of it, and
// path::pin_folder() holds the folder that component is in, through no link, so the open is
// issued inside it: a component swapped after the check is refused, and an open that creates
// or truncates reaches the file the check judged.
//
// Each case below drives the same primitives in the order two threads produce. It checks both
// that the unguarded open really does reach the other file (otherwise the case proves nothing)
// and that the pin refuses it.
//   scripts/test-host.sh
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "../../kernel/path.h"
#include "../../kernel/sandbox.h"

using namespace idroid;
namespace sb = idroid::sandbox;

static const char* kAppA = "/private/var/mobile/Containers/Data/Application/AAAAAAAA-1111-2222-3333-444444444444";
static const char* kAppB = "/private/var/mobile/Containers/Data/Application/BBBBBBBB-1111-2222-3333-444444444444";

static char g_root[path::kMax];
static int g_bad = 0;

static std::string H(const std::string& guest) { return std::string(g_root) + guest; }

static void mkdir_p(const std::string& host) {
  for (size_t i = 1; i <= host.size(); ++i) {
    if (i == host.size() || host[i] == '/') {
      std::string part = host.substr(0, i);
      if (!part.empty() && part != "/") mkdir(part.c_str(), 0755);
    }
  }
}

static std::string slurp(const std::string& host) {
  FILE* f = fopen(host.c_str(), "rb");
  if (!f) return {};
  char buf[256] = {};
  size_t n = fread(buf, 1, sizeof buf - 1, f);
  fclose(f);
  return std::string(buf, n);
}

static void write_at(const std::string& host, const char* text) {
  FILE* f = fopen(host.c_str(), "wb");
  if (!f) return;
  fputs(text, f);
  fclose(f);
}

static void ok(const char* what, bool good) {
  printf("%s: %s\n", good ? "PASS" : "FAIL", what);
  if (!good) ++g_bad;
}

// The guest path as do_open_impl() gets it, and the policy's answer about it.
static bool resolve_and_judge(const std::string& guest, char* host) {
  char canon[path::kMax];
  if (path::resolve(guest.c_str(), true, host, canon) != 0) {
    printf("FAIL: %s does not resolve\n", guest.c_str());
    ++g_bad;
    return false;
  }
  sb::PolicyContext ctx{};
  ctx.euid = 501;  // every third-party app is mobile on iOS
  ctx.self_container = kAppA;
  const bool denied = sb::should_deny_path(ctx, canon, true);
  printf("policy on %s -> %s\n", canon, denied ? "denied" : "allowed");
  if (denied) {
    printf("FAIL: the app's own path should be allowed\n");
    ++g_bad;
    return false;
  }
  return true;
}

int main() {
  const char* tmp = getenv("TMPDIR");
  if (!tmp || !*tmp) tmp = "/tmp";
  snprintf(g_root, sizeof g_root, "%s/opentest.XXXXXX", tmp);
  if (!mkdtemp(g_root)) {
    perror("mkdtemp");
    return 2;
  }
  path::set_root(g_root);
  mkdir_p(H(std::string(kAppA) + "/stage"));
  mkdir_p(H(std::string(kAppB) + "/Documents"));

  // 1. The last component takes a link's place between the check and the open.
  {
    const std::string guest = std::string(kAppA) + "/stage/f";
    const std::string own = H(guest);
    const std::string victim = H(std::string(kAppB) + "/Documents/secret");
    write_at(own, "mine");
    write_at(victim, "another app's data");
    char host[path::kMax];
    if (!resolve_and_judge(guest, host)) return 1;
    char pinned[path::kMax];
    int err = 0;
    const int pfd = path::pin_folder(host, pinned, sizeof pinned, &err);
    ok("the folder the last component is in pins", pfd >= 0);

    unlink(host);
    if (symlink(victim.c_str(), host) != 0) perror("symlink");
    const int loose = open(host, O_WRONLY | O_TRUNC);  // the open without the guard
    const bool reached = loose >= 0 && write(loose, "overwritten", 11) == 11 &&
                         slurp(victim) == "overwritten";
    if (loose >= 0) close(loose);
    ok("the unguarded open reaches another app's file, so the case is real", reached);
    const int nofollow = open(host, O_WRONLY | O_TRUNC | O_NOFOLLOW);
    ok("O_NOFOLLOW refuses the link the last component became", nofollow < 0);
    if (nofollow >= 0) close(nofollow);
    if (pfd >= 0) close(pfd);
  }

  // 2. A folder above the last component takes a link's place instead: O_NOFOLLOW has nothing
  //    to say about it, and only holding the folder answers.
  {
    const std::string guest = std::string(kAppA) + "/stage/dir/g";
    mkdir_p(H(std::string(kAppA) + "/stage/dir"));
    mkdir_p(H(std::string(kAppB) + "/dir"));
    write_at(H(guest), "mine");
    write_at(H(std::string(kAppB) + "/dir/g"), "another app's data");
    char host[path::kMax];
    if (!resolve_and_judge(guest, host)) return 1;

    // The other thread's step first, with the folder not yet held: the pin must refuse it
    // rather than hold what the link points at.
    rename(H(std::string(kAppA) + "/stage/dir").c_str(), H(std::string(kAppA) + "/stage/dir.old").c_str());
    if (symlink(H(std::string(kAppB) + "/dir").c_str(),
                H(std::string(kAppA) + "/stage/dir").c_str()) != 0)
      perror("symlink");
    char refused[path::kMax];
    int err = 0;
    const int lost = path::pin_folder(host, refused, sizeof refused, &err);
    ok("a folder that became a link is refused, not held", lost == -2 && err == ELOOP);

    const int loose = open(host, O_WRONLY | O_TRUNC | O_NOFOLLOW);  // O_NOFOLLOW does not help here
    const bool reached = loose >= 0 && write(loose, "overwritten", 11) == 11 &&
                         slurp(H(std::string(kAppB) + "/dir/g")) == "overwritten";
    if (loose >= 0) close(loose);
    ok("the unguarded open reaches another app's file through the swapped folder", reached);
  }

  // 3. The folder is held first, then swapped: the open is issued inside the folder the check
  //    judged, so the other app's file is neither written nor truncated.
  {
    const std::string guest = std::string(kAppA) + "/stage/pin/keep";
    mkdir_p(H(std::string(kAppA) + "/stage/pin"));
    write_at(H(guest), "mine");
    write_at(H(std::string(kAppB) + "/dir/keep"), "another app's data");
    char host[path::kMax];
    if (!resolve_and_judge(guest, host)) return 1;
    char pinned[path::kMax];
    int err = 0;
    const int pfd = path::pin_folder(host, pinned, sizeof pinned, &err);
    ok("the folder pins before the swap", pfd >= 0);

    rename(H(std::string(kAppA) + "/stage/pin").c_str(), H(std::string(kAppA) + "/stage/pin.old").c_str());
    if (symlink(H(std::string(kAppB) + "/dir").c_str(), H(std::string(kAppA) + "/stage/pin").c_str()) != 0)
      perror("symlink");
    if (pfd >= 0) {
      const int held = open(pinned, O_WRONLY | O_TRUNC | O_NOFOLLOW);
      if (held >= 0) close(held);
      ok("the open through the held folder truncates the app's own file",
         slurp(H(std::string(kAppA) + "/stage/pin.old/keep")).empty());
      ok("the other app's file is not truncated", slurp(H(std::string(kAppB) + "/dir/keep")) == "another app's data");
    }
    const int loose = open(host, O_WRONLY | O_TRUNC | O_NOFOLLOW);
    const bool truncated = loose >= 0 && slurp(H(std::string(kAppB) + "/dir/keep")).empty();
    if (loose >= 0) close(loose);
    ok("the unguarded open truncates the other app's file, so the case is real", truncated);
    if (pfd >= 0) close(pfd);
  }

  // 4. The same, with a folder outside the guest root as the target.
  {
    char outside[path::kMax];
    snprintf(outside, sizeof outside, "%s/opentest-outside.XXXXXX", tmp);
    if (!mkdtemp(outside)) {
      perror("mkdtemp");
      return 2;
    }
    write_at(std::string(outside) + "/h", "host file");
    mkdir_p(H(std::string(kAppA) + "/stage/out"));
    const std::string guest = std::string(kAppA) + "/stage/out/h";
    write_at(H(guest), "mine");
    char host[path::kMax];
    if (!resolve_and_judge(guest, host)) return 1;
    char pinned[path::kMax];
    int err = 0;
    const int pfd = path::pin_folder(host, pinned, sizeof pinned, &err);
    ok("the folder pins before the swap", pfd >= 0);

    rename(H(std::string(kAppA) + "/stage/out").c_str(), H(std::string(kAppA) + "/stage/out.old").c_str());
    if (symlink(outside, H(std::string(kAppA) + "/stage/out").c_str()) != 0) perror("symlink");
    if (pfd >= 0) {
      const int held = open(pinned, O_WRONLY | O_TRUNC | O_NOFOLLOW);
      if (held >= 0) close(held);
      ok("the host file outside the guest root is not truncated", slurp(std::string(outside) + "/h") == "host file");
    }
    const int loose = open(host, O_WRONLY | O_TRUNC | O_NOFOLLOW);
    const bool truncated = loose >= 0 && slurp(std::string(outside) + "/h").empty();
    if (loose >= 0) close(loose);
    ok("the unguarded open truncates the host file, so the case is real", truncated);
    if (pfd >= 0) close(pfd);
    unlink((std::string(outside) + "/h").c_str());
    rmdir(outside);
  }

  char cleanup[path::kMax + 16];
  snprintf(cleanup, sizeof cleanup, "rm -rf %s", g_root);
  if (system(cleanup) != 0) fprintf(stderr, "cleanup failed\n");
  printf("opentoctou: %s\n", g_bad ? "a name changed under the check still reaches its target"
                                   : "the open reaches the file the check judged");
  return g_bad == 0 ? 0 : 1;
}

// path.cpp logs through the kernel's logger; this test needs none of it.
namespace idroid {
uint32_t g_log_mask = 0;
void logf(const char*, ...) {}
}  // namespace idroid
