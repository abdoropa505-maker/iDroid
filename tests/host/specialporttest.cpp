// SPDX-License-Identifier: GPL-3.0-or-later

// task_get_special_port / task_set_special_port act on a task, and the task they act on must
// be the one the request was sent to. kernel/mig.cpp's cases take the task slot straight from
// rq.kobj_data, which is the *destination port's* data for whatever kernel object the request
// was sent to (kernel/ipc.cpp: kind/kdata come from g->ports[re->port] before
// serve_kobject_message). A port that is no task port still carries a small number there: an
// eventlink end carries 0 (ipc.cpp: eventlink_create sets kobj_data = 0), a memory entry or a
// fileport its own id. So a request sent to one of those asks for task 0's task port, and
// ipc::special_port_get answers with a send right to it (which 1, 5 and 6 are the task port).
//
// The sibling routine right below (task_threads, mig.cpp) checks both the kind and that the
// task is the caller's; these two check neither.
//
// The suite reuses proclifecycle.cpp's stubs and its real process/IPC tables. It does not
// include kernel/mach.cpp: every routine here is reachable from ipc.cpp, proc.cpp and mig.cpp,
// and mach.cpp's trap::mach drags in the rest of the kernel that a host test does not build.
//
// Every stage prints before it runs and every expectation prints its result instead of
// aborting, so a failure anywhere still leaves the whole log behind: proclifecycle.cpp's
// check() ends the process with fatal(), which loses buffered stdout.
//   scripts/test-host.sh
#define main proclifecycle_suite_main
#include "proclifecycle.cpp"
#undef main

#include <unistd.h>

// MIG ids, kernel/gen/mig_names.inc.
static constexpr uint32_t kTaskGetSpecialPort = 3409;
static constexpr uint32_t kTaskSetSpecialPort = 3410;
static constexpr uint32_t kMachPortsRegister = 3403;
static constexpr uint32_t kTaskResume = 3408;
// TASK_KERNEL_PORT: what special_port_get answers with the task's task port for.
static constexpr int32_t kTaskKernelPort = 1;

static int g_failures;
static const char* g_stage = "start";

static void stage(const char* s) {
  g_stage = s;
  printf("-- %s\n", s);
  fflush(stdout);
}

static void expect(bool ok, const char* why) {
  printf("%s %s\n", ok ? "ok  " : "FAIL", why);
  fflush(stdout);
  if (!ok) ++g_failures;
}

static void on_abort(int sig) {
  char buf[256];
  const char* p = g_stage;
  int n = 0;
  for (const char* s = "aborted during stage: "; *s && n < 200; ++s) buf[n++] = *s;
  for (int i = 0; p[i] && n < 240; ++i) buf[n++] = p[i];
  buf[n++] = '\n';
  ssize_t ignored = write(2, buf, static_cast<size_t>(n));
  (void)ignored;
  _exit(128 + sig);
}

// The reply's RetCode sits after the 24-byte header and the 8-byte NDR record.
static int32_t reply_ret(const uint8_t* out, uint32_t out_size) {
  int32_t ret = -1;
  if (out_size >= 24 + 8 + 4) memcpy(&ret, out + 24 + 8, sizeof ret);
  return ret;
}

// One request sent to a port, with the data that port carries.
static int32_t send_request(idroid::mig::Kobj kind, uint64_t kdata, uint32_t id, uint32_t data) {
  idroid::mig::Request rq{};
  rq.bits = 0;
  rq.size = 24 + 8 + 4;
  rq.id = id;
  rq.data = data ? reinterpret_cast<const uint8_t*>(&data) : nullptr;
  rq.data_size = data ? 4 : 0;
  rq.kobj_data = kdata;
  uint8_t out[512] = {};
  uint32_t out_size = 0;
  uint64_t notifier = 0;
  idroid::trap::Ctx c{};
  idroid::mig::serve(c, kind, rq, out, sizeof out, &out_size, &notifier);
  const int32_t ret = reply_ret(out, out_size);
  printf("   serve(kind %d data %llu, id %u) -> ret %d, reply %u bytes:", static_cast<int>(kind),
         static_cast<unsigned long long>(kdata), id, ret, out_size);
  for (uint32_t i = 0; i < out_size && i < 40; ++i) printf(" %02x", out[i]);
  printf("\n");
  fflush(stdout);
  return ret;
}

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  for (int sig : {SIGABRT, SIGSEGV, SIGBUS}) signal(sig, on_abort);

  stage("tables");
  shm::init();
  p::init_first(1000);
  ipc::init(1000);
  expect(geteuid() != 0, "the caller runs unprivileged, as a sandboxed guest process does");

  stage("victim");
  Child victim = reserve_child(false, 0);
  printf("   victim: slot %d task %d pid %d, this task %d\n", victim.slot, victim.task,
         victim.pid, ipc::current_task());
  expect(victim.task > 0 && victim.task != ipc::current_task(), "another process is in the tables");

  stage("control");
  // Control: the same call for this process answers with this process's own task port, so a
  // refusal below would be the check and not a broken table.
  uint32_t own = 0;
  const int own_kr = ipc::special_port_get(ipc::current_task(), kTaskKernelPort, &own);
  uint64_t own_data = 0;
  const idroid::mig::Kobj own_kind = own ? ipc::kobject_of(own, &own_data) : idroid::mig::Kobj::kNone;
  printf("   special_port_get(self slot %d, %d) -> kr %d, name %#x, kind %d slot %llu\n",
         ipc::current_task(), kTaskKernelPort, own_kr, own, static_cast<int>(own_kind),
         static_cast<unsigned long long>(own_data));
  expect(own_kr == 0 && own_kind == idroid::mig::Kobj::kTask &&
             static_cast<int>(own_data) == ipc::current_task(),
         "the control answers for this process, so the refusal below is the check");

  stage("primitive");
  // What the primitive under the two routines hands out for another process's slot.
  uint32_t name = 0;
  const int kr = ipc::special_port_get(victim.task, kTaskKernelPort, &name);
  uint64_t data = 0;
  const idroid::mig::Kobj kind = name ? ipc::kobject_of(name, &data) : idroid::mig::Kobj::kNone;
  printf("   special_port_get(slot %d, %d) -> kr %d, name %#x, kind %d slot %llu\n", victim.task,
         kTaskKernelPort, kr, name, static_cast<int>(kind), static_cast<unsigned long long>(data));
  expect(kr == 0 && kind == idroid::mig::Kobj::kTask && static_cast<int>(data) == victim.task,
         "the primitive gives this process the other process's task control port");

  stage("eventlink");
  // A real eventlink end: what the guest creates with mach_eventlink_create, and the data the
  // kernel puts in that port. The value printed here is the one the send path passes on
  // (kernel/ipc.cpp: kind/kdata come from g->ports[re->port]).
  uint32_t ends[2] = {0, 0};
  ipc::eventlink_create(ends);
  uint64_t el_data = 0;
  const idroid::mig::Kobj el_kind = ends[0] ? ipc::kobject_of(ends[0], &el_data) : idroid::mig::Kobj::kNone;
  printf("   eventlink end %#x: kind %d, kobj_data %llu\n", ends[0], static_cast<int>(el_kind),
         static_cast<unsigned long long>(el_data));
  expect(el_kind == idroid::mig::Kobj::kEventlink && el_data == 0,
         "an eventlink end carries kobj_data 0");

  stage("serve: task_get_special_port");
  const int32_t ret = send_request(el_kind, el_data, kTaskGetSpecialPort, kTaskKernelPort);
  expect(ret == 4 /*KERN_INVALID_ARGUMENT*/ || ret == 16 /*KERN_INVALID_TASK*/,
         "a request sent to a port that is not a task port is refused");

  stage("serve: task_set_special_port");
  expect(send_request(el_kind, el_data, kTaskSetSpecialPort, 0) != 0,
         "task_set_special_port sent to a port that is not a task port is refused");

  stage("serve: mach_ports_register, task_resume");
  // Two more routines that take the task from rq.kobj_data: mach_ports_register (writes the
  // task's three registered ports) and task_resume. Neither checks the port's kind, and both
  // answer KERN_SUCCESS for the slot the eventlink end carries.
  expect(send_request(el_kind, el_data, kMachPortsRegister, 0) != 0,
         "mach_ports_register sent to a port that is not a task port is refused");
  expect(send_request(el_kind, el_data, kTaskResume, 0) != 0,
         "task_resume sent to a port that is not a task port is refused");

  stage("what slot 0 reaches");
  // And what that slot's task port would have been: the first task's, as special_port_get
  // answers for the data an eventlink end carries. It is a different task from the victim, so
  // the request never reaches the victim's port.
  uint32_t zero_name = 0;
  const int zero_kr = ipc::special_port_get(0, kTaskKernelPort, &zero_name);
  uint64_t zero_data = 0;
  const idroid::mig::Kobj zero_kind = zero_name ? ipc::kobject_of(zero_name, &zero_data) : idroid::mig::Kobj::kNone;
  printf("   special_port_get(0, %d) -> kr %d, name %#x, kind %d slot %llu\n", kTaskKernelPort,
         zero_kr, zero_name, static_cast<int>(zero_kind), static_cast<unsigned long long>(zero_data));
  expect(zero_kr != 0 || static_cast<int>(zero_data) != victim.task,
         "slot 0 is a different task from the victim");

  printf("specialporttest: %d failed\n", g_failures);
  return g_failures ? 1 : 0;
}
