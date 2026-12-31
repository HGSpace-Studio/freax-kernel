#ifndef FREAX_SCHED_H
#define FREAX_SCHED_H

#include <freax/types.h>
#include <freax/list.h>
#include <freax/fpu.h>

struct freax_fd;

struct mm_struct;

#define TASK_NAME_LEN 20
#define TASK_STACK_SIZE (128 * 1024)
#define TASK_SYSCALL_WORDS 64

enum task_state {
    TASK_READY = 0,
    TASK_RUNNING = 1,
    TASK_BLOCKED = 2,
    TASK_DEAD = 3,
    TASK_ZOMBIE = 4,
};

enum task_flags {
    TF_KERNEL = 1u << 0,
    TF_IDLE = 1u << 1,
    TF_USER = 1u << 2,
    TF_SLEEPING = 1u << 3,
    TF_LINUX_ABI = 1u << 4,
};

struct task {
    u64 rsp;
    struct list_head run_node;
    struct list_head all_node;
    struct list_head child_node;
    pid_t pid;
    pid_t tgid;
    pid_t pgid;
    pid_t sid;
    pid_t ppid;
    struct pid_ns *pid_ns;
    struct pid_ns *child_ns;
    struct mnt_ns *mnt_ns;
    char name[TASK_NAME_LEN];
    u32 state;
    u32 flags;
    u32 prio;
    u32 slice;
    u64 vruntime;
    u64 last_run_tsc;
    u64 kstack_top;
    u64 kstack_base;
    u64 cr3;
    u64 user_rip;
    u64 user_rsp;
    int exit_code;
    void *stack_alloc;
    struct list_head children;
    struct list_head siblings;
    struct task *sleep_next;
    u64 wake_at_ms;
    u32 weight;
    u64 ticks_used;
    struct mm_struct *mm;
    struct mm_struct *active_mm;
    void *fork_frame;
    u64 fs_base;
    u64 clear_child_tid;
    void *vfork_done;
    u64 set_child_tid;
    u64 robust_list;
    u8 fpu_state[FX_FPU_STATE_SIZE] __attribute__((aligned(64)));
    bool fpu_initialized;
    u32 uid;
    u32 gid;
    u64 capabilities;
    bool syscall_restricted;
    u64 syscall_allowed[TASK_SYSCALL_WORDS];
    char cwd[256];
    char exe_path[256];
    struct freax_fd *fds;
    u32 sig_pending;
    u32 sig_blocked;
    u64 sig_handler[64];
    u64 sig_restorer[64];
    u64 sig_flags[64];
    u64 sig_mask[64];
    u64 sig_altstack;
    u64 sig_altstack_size;
    u32 sig_altstack_flags;
    u32 lookup_refs;
    bool exit_switch_pending;
    u32 cpu_quota_pct;
    u32 quota_period_ms;
    u32 rlimit_nofile;
    u32 rlimit_nofile_max;
    u32 cgroup_id;
    u32 cgroup_pids_max;
    u64 rlimit_as;
    u64 rlimit_nproc;
    bool tty_raw;
    u32 personality;
    u64 alarm_at_ms;
    u64 itimer_next_ms;
    u64 itimer_interval_ms;
    u8 timer_armed;
    s64 sig_value[64];
    u64 quota_start_ms;
    u64 quota_used_ms;
    u64 quota_throttles;
    int nice;
    u32 policy;
    u32 rt_priority;
    u32 cpu;
    bool on_cpu;
    void *syscall_regs;
    u64 cpu_affinity;
    u64 dbg_rip;
    u64 dbg_sysno;
    u64 dbg_a0;
    u64 dbg_a1;
    u64 dbg_a2;
    u64 dbg_a3;
    u64 dbg_live_rip;
    u64 dbg_live_cs;
};

void sched_init(void);
bool sched_is_ready(void);
void sched_ap_init(u32 cpu);
void sched_finish_switch(void);
void sched_trampoline_enter(void);
struct task *sched_current(void);
struct task *kthread_create(const char *name, void (*fn)(void *), void *arg);
struct task *kthread_create_stopped(const char *name, void (*fn)(void *));
void sched_start_task(struct task *task);
void sched_discard_task(struct task *task);
void schedule(void);
void preempt_disable(void);
void preempt_enable(void);
bool preempt_disabled(void);
void schedule_preempt(void);
void sched_preempt_point(void);
void sched_tick(void);
void sched_yield(void);
void sched_block(void);
void sched_prepare_block(void);
void sched_prepare_block_timeout(u64 timeout_ms);
void sched_wake(struct task *task);
void sched_sleep_ms(u64 ms);
struct task *kthread_create_weight(const char *name, void (*fn)(void *), void *arg,
                                   u32 weight);
u64 sched_ticks_of(struct task *t);
void kthread_exit(void) __attribute__((noreturn));
void sched_exit(int code) __attribute__((noreturn));
void sched_exit_group(int code) __attribute__((noreturn));
u32 sched_user_task_count(u32 uid);
u32 sched_cgroup_task_count(u32 cgroup_id);
int sched_wait(pid_t pid, int *status);
int sched_wait_nowait(pid_t pid, int *status);
int sched_fatal_signal(struct task *t);
struct task *sched_current(void);
bool sched_has_children(void);
struct task *sched_find_task(pid_t pid);
void sched_put_task(struct task *task);
int sched_thread_ids(pid_t tgid, pid_t *out, int max);
bool sched_is_thread(pid_t tgid, pid_t tid);
void sched_kill(struct task *t, int sig);
void sched_dump(void);
int sched_task_lines(char *buf, usize cap);
u32 sched_task_count(void);
bool sched_test_fd_tables_valid(void);
u64 sched_switch_count(void);
u64 sched_fake_yield_count(void);
u64 sched_yield_count(void);
u64 sched_idle_ticks(void);
void sched_debug_user_tasks(void);

#endif
