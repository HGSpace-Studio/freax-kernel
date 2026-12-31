#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/sched.h>
#include <freax/vfs.h>
#include <freax/pidns.h>
#include <freax/mm.h>
#include <freax/panic.h>
#include <freax/errno.h>
#include <uapi/freax/syscall.h>
#include <freax/spinlock.h>
#include <freax/time.h>
#include <asm/cpu.h>
#include <asm/idt.h>
#include <asm/pgtable.h>
#include <asm/percpu.h>
#include <freax/rcu.h>
#include <freax/mm_types.h>
#include <freax/fs.h>
#include <freax/syscall.h>
#include <freax/net.h>
#include <freax/fpu.h>
#include <freax/futex.h>
#include <asm/smp.h>
#include <asm/boot.h>

_Static_assert(offsetof(struct task, rsp) == 0, "sched_switch requires rsp at offset 0");

extern void sched_switch(struct task *prev, struct task *next);
extern void kthread_trampoline(void);

#define SCHED_SLICE_BASE 4
#define SCHED_GRANULARITY 4096ull
#define SCHED_SLEEP_BONUS (SCHED_GRANULARITY * 2)
#define FX_POLICY_FIFO 1u
#define FX_POLICY_RR   2u

static bool sched_is_rt(const struct task *t)
{
    return t && (t->policy == FX_POLICY_FIFO || t->policy == FX_POLICY_RR);
}
#define SCHED_WEIGHT     1024
#define SCHED_INIT_RFLAGS 0x202ull
#define TASK_STACK_ORDER 5

_Static_assert((PAGE_SIZE << TASK_STACK_ORDER) == TASK_STACK_SIZE, "task stack order mismatch");

DEFINE_PER_CPU(struct list_head, run_queue_head);
DEFINE_PER_CPU(struct task *, cur_task);
DEFINE_PER_CPU(volatile u32, need_resched);
DEFINE_PER_CPU(u32, in_schedule);
DEFINE_PER_CPU(u64, nr_switches);
DEFINE_PER_CPU(u64, fake_yield);
DEFINE_PER_CPU(u64, yield_calls);
DEFINE_PER_CPU(u64, idle_ticks);
DEFINE_PER_CPU(u64, last_vruntime);
static struct task *sleeper_head;
DEFINE_PER_CPU(u32, preempt_count);
DEFINE_PER_CPU(struct task *, switch_prev);
DEFINE_PER_CPU(u64, dbg_idle_tick_q);
DEFINE_PER_CPU(u64, dbg_preempt_pt);
DEFINE_PER_CPU(u64, dbg_sched_from_idle);
DEFINE_PER_CPU(u64, dbg_sched_to_nonidle);

u32 sched_dbg_need_resched(u32 cpu)
{
    return cpu < PERCPU_MAX_CPUS ? *per_cpu_ptr(need_resched, cpu) : 0;
}

u64 sched_dbg_lv(u32 cpu)
{
    if (cpu >= PERCPU_MAX_CPUS)
        return 0;
    return *((u64 *)(uintptr_t)(percpu_base(cpu) + PERCPU_OFFSET(last_vruntime)));
}

u64 sched_dbg_counter(u32 cpu, int which)
{
    if (cpu >= PERCPU_MAX_CPUS)
        return 0;
    if (which == 0)
        return *per_cpu_ptr(dbg_idle_tick_q, cpu);
    if (which == 1)
        return *per_cpu_ptr(dbg_preempt_pt, cpu);
    if (which == 2)
        return *per_cpu_ptr(dbg_sched_from_idle, cpu);
    return *per_cpu_ptr(dbg_sched_to_nonidle, cpu);
}

static struct list_head all_tasks = LIST_HEAD_INIT(all_tasks);
static struct task *idle_tasks[PERCPU_MAX_CPUS];
static u32 ap_ready_mask;
static struct task *orphan_reaper;
#define TRACE_SLOTS 192

struct trace_ev {
    u32 pid;
    u32 arg;
    u8  kind;
    u8  pad[3];
};

static struct trace_ev trace_log[TRACE_SLOTS];
static u32 trace_head;
static u32 trace_total;

static void trace_add(u8 kind, u32 pid, u32 arg)
{
    u32 h = trace_head % TRACE_SLOTS;

    trace_log[h].kind = kind;
    trace_log[h].pid = pid;
    trace_log[h].arg = arg;
    trace_head++;
    trace_total++;
}

void sched_trace_dump(void)
{
    u32 start = (trace_total > TRACE_SLOTS) ? (trace_head - TRACE_SLOTS) : 0;

    pr_info("trace: total=%u\n", trace_total);
    for (u32 i = start; i < trace_head; i++) {
        struct trace_ev *e = &trace_log[i % TRACE_SLOTS];

        pr_info("trace %u: kind=%u pid=%u arg=%u\n", i, e->kind, e->pid, e->arg);
    }
}

static struct spinlock sched_lock = SPINLOCK_INITIALIZER("sched");
static pid_t next_pid = 1;
static volatile u32 sched_ready;

#define current       (*this_cpu_ptr(cur_task))
#define run_queue     (*this_cpu_ptr(run_queue_head))
#define need_resched  (*this_cpu_ptr(need_resched))
#define in_schedule   (*this_cpu_ptr(in_schedule))
#define nr_switches   (*this_cpu_ptr(nr_switches))
#define fake_yield    (*this_cpu_ptr(fake_yield))
#define yield_calls   (*this_cpu_ptr(yield_calls))
#define idle_ticks    (*this_cpu_ptr(idle_ticks))
#define last_vruntime (*this_cpu_ptr(last_vruntime))
#define switch_prev   (*this_cpu_ptr(switch_prev))

static bool task_is_idle(const struct task *t)
{
    return t && (t->flags & TF_IDLE);
}

static struct task *this_idle(void)
{
    u32 cpu = percpu_ready() ? percpu_cpu_id() : 0;

    if (cpu >= PERCPU_MAX_CPUS || !idle_tasks[cpu])
        return idle_tasks[0];
    return idle_tasks[cpu];
}

void sched_finish_switch(void)
{
    u64 flags = spin_lock_irqsave(&sched_lock);
    struct task *prev = switch_prev;

    if (prev) {
        __atomic_store_n(&prev->exit_switch_pending, false, __ATOMIC_RELEASE);
        prev->on_cpu = false;
        switch_prev = NULL;
    }
    spin_unlock_irqrestore(&sched_lock, flags);
}

static void task_initial_frame(struct task *t, void (*fn)(void *), void *arg)
{
    u64 *sp = (u64 *)(uintptr_t)(t->kstack_top - sizeof(u64) * 8);

    sp[0] = 0;
    sp[1] = 0;
    sp[2] = 0;
    sp[3] = (u64)(uintptr_t)arg;
    sp[4] = (u64)(uintptr_t)fn;
    sp[5] = 0;
    sp[6] = SCHED_INIT_RFLAGS;
    sp[7] = (u64)(uintptr_t)kthread_trampoline;
    t->rsp = (u64)(uintptr_t)sp;
}

static struct task *task_alloc(const char *name)
{
    struct task *t = kzalloc(sizeof(struct task));

    if (!t)
        return NULL;
    struct page *pages = alloc_pages(TASK_STACK_ORDER, MIGRATE_UNMOVABLE);
    void *stack;

    if (!pages) {
        kfree(t);
        return NULL;
    }
    stack = page_address(pages);
    memset(stack, 0, TASK_STACK_SIZE);
    t->stack_alloc = stack;
    t->kstack_base = (u64)(uintptr_t)stack;
    t->kstack_top = (u64)(uintptr_t)stack + TASK_STACK_SIZE;
    *(u64 *)t->kstack_base = 0x5A5A5A5A5A5A5A5Aull;
    t->fds = fs_fd_table_alloc();
    if (!t->fds) {
        free_pages(pages, TASK_STACK_ORDER);
        kfree(t);
        return NULL;
    }
    t->pid = __atomic_fetch_add(&next_pid, 1, __ATOMIC_RELAXED);
    t->tgid = t->pid;
    t->pgid = t->pid;
    t->sid = t->pid;
    t->mnt_ns = current ? current->mnt_ns : mnt_ns_default();
    if (!t->mnt_ns)
        t->mnt_ns = mnt_ns_default();
    mnt_ns_get(t->mnt_ns);
    strlcpy(t->cwd, "/", sizeof(t->cwd));
    t->ppid = current ? current->pid : 0;
    strlcpy(t->name, name, TASK_NAME_LEN);
    t->state = TASK_READY;
    t->flags = TF_KERNEL;
    t->prio = 120;
    t->weight = 1;
    t->nice = 0;
    t->policy = 0;
    t->rt_priority = 0;
    t->cpu = percpu_ready() ? percpu_cpu_id() : 0;
    {
        u32 probed = smp_cpus_online();

        if (probed >= 64)
            t->cpu_affinity = ~0ull;
        else
            t->cpu_affinity = (1ull << probed) - 1ull;
    }
    t->ticks_used = 0;
    t->rlimit_nofile = 1024;
    t->rlimit_nofile_max = 4096;
    t->cgroup_id = 0;
    t->cgroup_pids_max = 0;
    t->rlimit_as = FX_RLIMIT_INFINITY;
    t->rlimit_nproc = FX_RLIMIT_INFINITY;
    t->personality = 0;
    t->alarm_at_ms = 0;
    t->itimer_next_ms = 0;
    t->itimer_interval_ms = 0;
    t->timer_armed = 0;
    memset(t->sig_value, 0, sizeof(t->sig_value));
    t->slice = SCHED_SLICE_BASE;
    t->cr3 = read_cr3();
    t->user_rsp = 0;
    t->exit_code = 0;
    list_init(&t->children);
    list_init(&t->siblings);
    list_init(&t->run_node);
    list_init(&t->all_node);
    list_init(&t->child_node);
    fpu_init(t);
    return t;
}

static void enqueue_at(struct list_head *queue, struct task *t)
{
    struct task *pos;

    t->state = TASK_READY;
    list_for_each_entry(pos, queue, run_node) {
        if (t->vruntime < pos->vruntime) {
            list_add_tail(&t->run_node, &pos->run_node);
            return;
        }
    }
    list_add_tail(&t->run_node, queue);
}

static void enqueue(struct task *t)
{
    enqueue_at(&run_queue, t);
}

static void dequeue(struct task *t)
{
    list_del_init(&t->run_node);
}

static void sleeper_unlink_locked(struct task *t)
{
    struct task **pp = &sleeper_head;

    if (!(t->flags & TF_SLEEPING) && !t->sleep_next)
        return;
    while (*pp) {
        if (*pp == t) {
            *pp = t->sleep_next;
            break;
        }
        pp = &(*pp)->sleep_next;
    }
    t->sleep_next = NULL;
    t->flags &= ~TF_SLEEPING;
}

static void task_wake_locked(struct task *t)
{
    if (!t || task_is_idle(t))
        return;
    sleeper_unlink_locked(t);
    if (t->state != TASK_BLOCKED && t->state != TASK_READY)
        return;
    t->last_run_tsc = read_tsc();
    if (last_vruntime > SCHED_SLEEP_BONUS &&
        t->vruntime + SCHED_SLEEP_BONUS < last_vruntime)
        t->vruntime = last_vruntime - SCHED_SLEEP_BONUS;
    t->state = TASK_READY;
    if (list_empty(&t->run_node))
        enqueue(t);
}


#define SCHED_MIN_WEIGHT 1
#define SCHED_MAX_WEIGHT 64

static void sleepers_wake(void);
static void orphan_reaper_main(void *arg);
static void adopt_children_locked(struct task *parent);

static struct task *pick_next(void)
{
    struct task *pos;
    struct task *best_rt = NULL;
    struct task *best = NULL;

    u32 self = percpu_ready() ? percpu_cpu_id() : 0;

    list_for_each_entry(pos, &run_queue, run_node) {
        if (pos->on_cpu || pos->state != TASK_READY)
            continue;
        if (self < 64 && !(pos->cpu_affinity & (1ull << self)))
            continue;
        if (sched_is_rt(pos)) {
            if (!best_rt || pos->rt_priority > best_rt->rt_priority ||
                (pos->rt_priority == best_rt->rt_priority &&
                 pos->vruntime < best_rt->vruntime))
                best_rt = pos;
            continue;
        }
        if (!best || pos->vruntime < best->vruntime)
            best = pos;
    }
    if (best_rt)
        return best_rt;
    return best ? best : this_idle();
}

static u64 sched_per_ms;

static void account(struct task *t)
{
    u64 now = read_tsc();
    u64 delta = now - t->last_run_tsc;
    u64 min_delta = time_tsc_hz() / 1000ull;

    if (min_delta == 0)
        min_delta = 1;
    if (delta < min_delta)
        delta = min_delta;

    t->last_run_tsc = now;
    u64 hz = time_tsc_hz();

    if (hz) {
        u32 weight = t->weight ? t->weight : SCHED_MIN_WEIGHT;
        u64 per_ms = sched_per_ms;

        if (!per_ms) {
            per_ms = hz / 1000ull + 1;
            sched_per_ms = per_ms;
        }
        t->vruntime += (delta * SCHED_WEIGHT) / (per_ms * (u64)weight);
    }
    if (t->vruntime > last_vruntime)
        last_vruntime = t->vruntime;
}

static void idle_main(void *arg)
{
    (void)arg;
    for (;;) {
        idle_ticks++;
        sti();
        halt();
        cli();
    }
}

void sched_trampoline_enter(void)
{
    in_schedule = 0;
    sched_finish_switch();
    sti();
}

u32 sched_cgroup_task_count(u32 cgroup_id)
{
    struct task *t;
    u32 count = 0;
    u64 flags = spin_lock_irqsave(&sched_lock);

    list_for_each_entry(t, &all_tasks, all_node) {
        if ((t->flags & TF_USER) && t->cgroup_id == cgroup_id)
            count++;
    }
    spin_unlock_irqrestore(&sched_lock, flags);
    return count;
}

u32 sched_user_task_count(u32 uid)
{
    struct task *t;
    u32 count = 0;
    u64 flags = spin_lock_irqsave(&sched_lock);

    list_for_each_entry(t, &all_tasks, all_node) {
        if ((t->flags & TF_USER) && t->uid == uid)
            count++;
    }
    spin_unlock_irqrestore(&sched_lock, flags);
    return count;
}

void sched_init(void)
{
    list_init(&run_queue);
    sleeper_head = NULL;
    idle_tasks[0] = task_alloc("idle");

    if (!idle_tasks[0])
        panic("sched: cannot allocate idle task");
    idle_tasks[0]->flags |= TF_IDLE;
    idle_tasks[0]->prio = 0;
    idle_tasks[0]->state = TASK_RUNNING;
    idle_tasks[0]->on_cpu = true;
    idle_tasks[0]->last_run_tsc = read_tsc();
    trace_add(1, (u32)idle_tasks[0]->pid, 0);
    task_initial_frame(idle_tasks[0], idle_main, NULL);
    list_add_tail(&idle_tasks[0]->all_node, &all_tasks);
    current = idle_tasks[0];
    ap_ready_mask = 1u;
    sched_ready = 1;
    orphan_reaper = kthread_create("reaper", orphan_reaper_main, NULL);
    if (!orphan_reaper)
        panic("sched: cannot allocate orphan reaper");
}

bool sched_is_ready(void)
{
    return sched_ready != 0;
}

void sched_ap_init(u32 cpu)
{
    struct task *idle;
    u64 flags;

    if (cpu >= PERCPU_MAX_CPUS)
        panic("sched: ap cpu %u out of range", cpu);
    list_init(&run_queue);
    last_vruntime = 0;
    idle = task_alloc("idle");
    if (!idle)
        panic("sched: cannot allocate ap idle task");
    idle->flags |= TF_IDLE;
    idle->prio = 0;
    idle->state = TASK_RUNNING;
    idle->cpu = cpu;
    idle->on_cpu = true;
    idle->last_run_tsc = read_tsc();
    task_initial_frame(idle, idle_main, NULL);
    flags = spin_lock_irqsave(&sched_lock);
    idle_tasks[cpu] = idle;
    list_add_tail(&idle->all_node, &all_tasks);
    current = idle;
    ap_ready_mask |= 1u << cpu;
    spin_unlock_irqrestore(&sched_lock, flags);
    syscall_init();
    pr_info("sched: cpu%u idle pid=%d online\n", cpu, (int)idle->pid);
    idle_main(NULL);
}

struct task *sched_current(void)
{
    return current;
}

static struct task *kthread_create_impl(const char *name, void (*fn)(void *),
                                        void *arg, bool stopped)
{
    struct task *t = task_alloc(name);
    u64 flags;

    if (!t)
        return NULL;
    task_initial_frame(t, fn, arg);
    flags = spin_lock_irqsave(&sched_lock);
    trace_add(1, (u32)t->pid, 0);
    if (stopped) {
        t->state = TASK_BLOCKED;
    } else {
        list_add_tail(&t->all_node, &all_tasks);
        if (current)
            list_add_tail(&t->child_node, &current->children);
        enqueue(t);
    }
    spin_unlock_irqrestore(&sched_lock, flags);
    return t;
}

struct task *kthread_create(const char *name, void (*fn)(void *), void *arg)
{
    return kthread_create_impl(name, fn, arg, false);
}

struct task *kthread_create_stopped(const char *name, void (*fn)(void *))
{
    return kthread_create_impl(name, fn, NULL, true);
}

void sched_start_task(struct task *task)
{
    u64 flags = spin_lock_irqsave(&sched_lock);

    if (task && task->state == TASK_BLOCKED && list_empty(&task->all_node)) {
        list_add_tail(&task->all_node, &all_tasks);
        if (current)
            list_add_tail(&task->child_node, &current->children);
        task_wake_locked(task);
    }
    spin_unlock_irqrestore(&sched_lock, flags);
}

void sched_yield(void)
{
    u64 flags = spin_lock_irqsave(&sched_lock);

    yield_calls++;

    if (current && current->state == TASK_RUNNING && !task_is_idle(current)) {
        account(current);
        current->state = TASK_READY;
        if (list_empty(&current->run_node))
            enqueue(current);
    }
    need_resched = 1;
    spin_unlock_irqrestore(&sched_lock, flags);
    schedule();
}

void sched_prepare_block(void)
{
    u64 flags = spin_lock_irqsave(&sched_lock);

    if (current && !task_is_idle(current)) {
        account(current);
        current->state = TASK_BLOCKED;
        dequeue(current);
    }
    need_resched = 1;
    spin_unlock_irqrestore(&sched_lock, flags);
}

void sched_prepare_block_timeout(u64 timeout_ms)
{
    u64 flags = spin_lock_irqsave(&sched_lock);

    if (current && !task_is_idle(current)) {
        account(current);
        if (!(current->flags & TF_SLEEPING)) {
            current->flags |= TF_SLEEPING;
            current->state = TASK_BLOCKED;
            dequeue(current);
            current->wake_at_ms = time_uptime_ms() + timeout_ms;
            current->sleep_next = sleeper_head;
            sleeper_head = current;
        }
    }
    need_resched = 1;
    spin_unlock_irqrestore(&sched_lock, flags);
}

void sched_block(void)
{
    sched_prepare_block();
    schedule();
}

void sched_wake(struct task *task)
{
    u64 flags = spin_lock_irqsave(&sched_lock);
    bool wake_preempt = false;

    if (task && task->state == TASK_BLOCKED) {
        bool higher = sched_is_rt(task) &&
                      (!sched_is_rt(current) ||
                       task->rt_priority > current->rt_priority);

        task_wake_locked(task);
        if (!current || higher || task->vruntime < current->vruntime) {
            need_resched = 1;
            wake_preempt = true;
        }
    }
    spin_unlock_irqrestore(&sched_lock, flags);
    if (wake_preempt && irqs_enabled() && !in_schedule && !preempt_disabled())
        schedule();
}

static void quota_account(void)
{
    struct task *t = current;
    u64 now;
    u64 period;
    u64 flags;

    if (!t || task_is_idle(t) || !t->cpu_quota_pct)
        return;
    now = time_uptime_ms();
    flags = spin_lock_irqsave(&sched_lock);
    period = t->quota_period_ms ? t->quota_period_ms : 100;
    if (!t->quota_start_ms || now - t->quota_start_ms >= period) {
        t->quota_start_ms = now;
        t->quota_used_ms = 0;
    }
    t->quota_used_ms++;
    if (t->quota_used_ms > (period * t->cpu_quota_pct) / 100) {
        t->flags |= TF_SLEEPING;
        t->state = TASK_BLOCKED;
        dequeue(t);
        t->wake_at_ms = t->quota_start_ms + period;
        t->sleep_next = sleeper_head;
        sleeper_head = t;
        t->quota_throttles++;
        need_resched = 1;
    }
    spin_unlock_irqrestore(&sched_lock, flags);
}


static void sched_timers_tick(u64 now)
{
    struct task *t;
    u64 flags = spin_lock_irqsave(&sched_lock);

    list_for_each_entry(t, &all_tasks, all_node) {
        bool fire = false;

        if (t->state == TASK_ZOMBIE || t->state == TASK_DEAD)
            continue;
        if (t->alarm_at_ms && now >= t->alarm_at_ms) {
            t->alarm_at_ms = 0;
            fire = true;
        }
        if (t->timer_armed && now >= t->itimer_next_ms) {
            fire = true;
            if (t->itimer_interval_ms)
                t->itimer_next_ms = now + t->itimer_interval_ms;
            else
                t->timer_armed = 0;
        }
        if (!fire)
            continue;
        t->sig_pending |= 1u << 13;
        if (t->state == TASK_BLOCKED)
            task_wake_locked(t);
    }
    spin_unlock_irqrestore(&sched_lock, flags);
}

static void sched_balance(void)
{
    u32 cpus;
    u32 self;
    struct task *pos;
    struct task *victim = NULL;
    u32 best = 0;
    u32 best_len = ~0u;
    u32 local_len = 0;
    u64 allowed;
    u64 flags;

    if (!sched_ready || !percpu_ready() ||
        strstr(boot_cmdline(), "nobalance"))
        return;
    cpus = smp_cpus_online();
    if (cpus <= 1 || cpus > PERCPU_MAX_CPUS)
        return;
    self = percpu_cpu_id();
    if (task_is_idle(current))
        return;
    flags = spin_lock_irqsave(&sched_lock);
    if (!(ap_ready_mask & (1u << self))) {
        spin_unlock_irqrestore(&sched_lock, flags);
        return;
    }
    list_for_each_entry(pos, &run_queue, run_node) {
        if (pos->state == TASK_READY && !pos->on_cpu &&
            !task_is_idle(pos)) {
            local_len++;
            if (!victim && (self >= 64 || !(pos->cpu_affinity & (1ull << self))))
                victim = pos;
        }
    }
    if (!local_len) {
        spin_unlock_irqrestore(&sched_lock, flags);
        return;
    }
    if (!victim) {
        list_for_each_entry(pos, &run_queue, run_node) {
            if (pos->state == TASK_READY && !pos->on_cpu &&
                !task_is_idle(pos)) {
                victim = pos;
                break;
            }
        }
    }
    if (!victim) {
        spin_unlock_irqrestore(&sched_lock, flags);
        return;
    }
    allowed = victim->cpu_affinity;
    for (u32 cpu = 0; cpu < cpus; cpu++) {
        struct list_head *q;
        struct task *cur;
        u32 len = 0;

        if (cpu == self || !(ap_ready_mask & (1u << cpu)) ||
            !(allowed & (1ull << cpu)))
            continue;
        cur = *per_cpu_ptr(cur_task, cpu);
        if (cur && !task_is_idle(cur))
            len++;
        q = per_cpu_ptr(run_queue_head, cpu);
        list_for_each_entry(pos, q, run_node) {
            if (pos->state == TASK_READY && !pos->on_cpu &&
                !task_is_idle(pos))
                len++;
        }
        if (len < best_len) {
            best_len = len;
            best = cpu;
        }
    }
    if (best == self || best_len + 1 >= local_len + 1) {
        spin_unlock_irqrestore(&sched_lock, flags);
        return;
    }
    list_move_tail(&victim->run_node, per_cpu_ptr(run_queue_head, best));
    victim->cpu = best;
    spin_unlock_irqrestore(&sched_lock, flags);
}

void sched_tick(void)
{
    u64 now;

    if (!sched_ready)
        return;
    if (!preempt_disabled())
        rcu_note_qs();
    if (!current)
        return;
    sleepers_wake();
    now = time_uptime_ms();
    sched_timers_tick(now);
    sched_balance();
    if (task_is_idle(current)) {
        if (!list_empty(&run_queue)) {
            need_resched = 1;
            (*this_cpu_ptr(dbg_idle_tick_q))++;
        }
        return;
    }
    current->ticks_used++;
    account(current);
    quota_account();
    struct task *pos;
    u64 minv = ~0ull;
    bool higher_rt = false;

    if (sched_is_rt(current)) {
        list_for_each_entry(pos, &run_queue, run_node) {
            if (sched_is_rt(pos) &&
                pos->rt_priority > current->rt_priority)
                higher_rt = true;
        }
        if (current->policy == FX_POLICY_RR) {
            if (current->slice > 0)
                current->slice--;
            if (current->slice == 0) {
                need_resched = 1;
                current->slice = SCHED_SLICE_BASE;
            }
        }
        if (higher_rt) {
            need_resched = 1;
            current->slice = SCHED_SLICE_BASE;
        }
        return;
    }
    list_for_each_entry(pos, &run_queue, run_node) {
        if (sched_is_rt(pos) || pos->vruntime < minv)
            minv = sched_is_rt(pos) ? 0 : pos->vruntime;
    }
    if (minv != ~0ull && current->vruntime > minv + SCHED_GRANULARITY) {
        need_resched = 1;
        current->slice = SCHED_SLICE_BASE;
    }
}

void schedule(void)
{
    struct task *prev;
    struct task *next;

    if (!sched_ready || in_schedule)
        return;
    sched_finish_switch();
    u64 flags = spin_lock_irqsave(&sched_lock);

    prev = current;
    if (prev && task_is_idle(prev))
        (*this_cpu_ptr(dbg_sched_from_idle))++;
    need_resched = 0;
    rcu_note_qs();
    if (prev && prev->state == TASK_RUNNING && !task_is_idle(prev)) {
        account(prev);
        prev->state = TASK_READY;
        if (list_empty(&prev->run_node))
            enqueue(prev);
    }
    next = pick_next();
    if (!next) {
        spin_unlock_irqrestore(&sched_lock, flags);
        return;
    }
    if (next == prev) {
        fake_yield++;
        if (!list_empty(&next->run_node))
            dequeue(next);
        next->state = TASK_RUNNING;
        next->last_run_tsc = read_tsc();
        spin_unlock_irqrestore(&sched_lock, flags);
        return;
    }
    if (!task_is_idle(next))
        dequeue(next);
    if (prev && task_is_idle(prev) && !task_is_idle(next))
        (*this_cpu_ptr(dbg_sched_to_nonidle))++;
    next->state = TASK_RUNNING;
    next->on_cpu = true;
    next->slice = SCHED_SLICE_BASE;
    next->last_run_tsc = read_tsc();
    current = next;
    if (next->mm)
        mm_switch(next->mm);
    else if (next->active_mm)
        mm_switch(next->active_mm);
    else
        mm_switch(mm_kernel());
    if (next->flags & TF_USER)
        write_msr(MSR_FS_BASE, next->fs_base);
    next->cpu = percpu_ready() ? percpu_cpu_id() : 0;
    nr_switches++;
    in_schedule = 1;
    switch_prev = prev;
    spin_unlock_irqrestore(&sched_lock, flags);
    syscall_set_user_context(next->kstack_top);
    fpu_switch(prev, next);
    sched_switch(prev, next);
    in_schedule = 0;
    sched_finish_switch();
}

void sched_sleep_ms(u64 ms)
{
    u64 flags;

    if (!percpu_ready()) {
        u64 target = time_uptime_ms() + ms;

        while (time_uptime_ms() < target)
            cpu_relax();
        return;
    }
    flags = spin_lock_irqsave(&sched_lock);
    if (!current) {
        spin_unlock_irqrestore(&sched_lock, flags);
        return;
    }
    if (task_is_idle(current)) {
        u64 target = time_uptime_ms() + ms;

        spin_unlock_irqrestore(&sched_lock, flags);
        while (time_uptime_ms() < target) {
            sti();
            halt();
            cli();
        }
        irq_restore(flags);
        return;
    }
    account(current);
    if (!(current->flags & TF_SLEEPING)) {
        current->flags |= TF_SLEEPING;
        current->state = TASK_BLOCKED;
        dequeue(current);
        current->wake_at_ms = time_uptime_ms() + ms;
        current->sleep_next = sleeper_head;
        sleeper_head = current;
    }
    need_resched = 1;
    spin_unlock_irqrestore(&sched_lock, flags);
    schedule();
    if (current->flags & TF_SLEEPING) {
        u64 irq = spin_lock_irqsave(&sched_lock);

        sleeper_unlink_locked(current);
        if (current->state != TASK_RUNNING)
            current->state = TASK_RUNNING;
        spin_unlock_irqrestore(&sched_lock, irq);
    }
}

static void sleepers_wake(void)
{
    u64 now = time_uptime_ms();
    struct task **pp = &sleeper_head;
    u64 flags = spin_lock_irqsave(&sched_lock);

    while (*pp) {
        struct task *t = *pp;

        if (t->wake_at_ms <= now) {
            *pp = t->sleep_next;
            t->sleep_next = NULL;
            t->flags &= ~TF_SLEEPING;
            t->last_run_tsc = read_tsc();
            t->state = TASK_READY;
            if (list_empty(&t->run_node))
                enqueue(t);
            need_resched = 1;
        } else {
            pp = &t->sleep_next;
        }
    }
    spin_unlock_irqrestore(&sched_lock, flags);
}

struct task *kthread_create_weight(const char *name, void (*fn)(void *), void *arg,
                                   u32 weight)
{
    struct task *t = kthread_create(name, fn, arg);

    if (!t)
        return NULL;
    if (weight < SCHED_MIN_WEIGHT)
        weight = SCHED_MIN_WEIGHT;
    if (weight > SCHED_MAX_WEIGHT)
        weight = SCHED_MAX_WEIGHT;
    t->weight = weight;
    return t;
}

u64 sched_ticks_of(struct task *t)
{
    return t ? t->ticks_used : 0;
}

void preempt_disable(void)
{
    if (!percpu_ready())
        return;
    (*this_cpu_ptr(preempt_count))++;
}

void preempt_enable(void)
{
    u32 *count;

    if (!percpu_ready())
        return;
    count = this_cpu_ptr(preempt_count);
    if (*count)
        (*count)--;
    if (!*count && need_resched && !in_schedule && irqs_enabled())
        schedule();
}

bool preempt_disabled(void)
{
    if (!percpu_ready())
        return false;
    return *this_cpu_ptr(preempt_count) != 0;
}

void schedule_preempt(void)
{
    if (need_resched && !preempt_disabled())
        schedule();
}

int sched_fatal_signal(struct task *t)
{
    u32 pend;

    if (!t)
        return 0;
    pend = t->sig_pending;
    if (!pend)
        return 0;
    if (pend & (1u << (FX_SIGINT - 1)))
        return FX_SIGINT;
    if (pend & (1u << (FX_SIGKILL - 1)))
        return FX_SIGKILL;
    if (pend & (1u << (FX_SIGTERM - 1)))
        return FX_SIGTERM;
    if (pend & (1u << (FX_SIGHUP - 1)))
        return FX_SIGHUP;
    if (pend & (1u << (3 - 1)))
        return 3;
    return 0;
}

void sched_preempt_point(void)
{
    struct task *t = sched_current();
    int sig;

    if (t && (t->flags & TF_USER)) {
        sig = sched_fatal_signal(t);
        if (sig)
            sched_exit(128 + sig);
    }
    if (sched_ready && need_resched && !preempt_disabled()) {
        if (t && task_is_idle(t))
            (*this_cpu_ptr(dbg_preempt_pt))++;
        schedule();
    }
}

static void wake_parent_locked(struct task *t)
{
    struct task *parent = NULL;
    struct task *pos;

    list_for_each_entry(pos, &all_tasks, all_node)
        if (pos->pid == t->ppid) {
            parent = pos;
            break;
        }
    if (parent) {
        parent->sig_pending |= 1u << (FX_SIGCHLD - 1);
        if (parent->state == TASK_BLOCKED) {
            trace_add(3, (u32)parent->pid, (u32)t->pid);
            task_wake_locked(parent);
        } else {
            trace_add(4, (u32)parent->pid, (u32)t->pid);
        }
    }
}

static void adopt_children_locked(struct task *parent)
{
    while (!list_empty(&parent->children)) {
        struct task *child = list_first_entry(&parent->children, struct task,
                                              child_node);

        list_move_tail(&child->child_node, &orphan_reaper->children);
        child->ppid = orphan_reaper->pid;
        if (child->state == TASK_ZOMBIE)
            task_wake_locked(orphan_reaper);
    }
}

static void reap_task(struct task *t)
{
    struct page *stack;

    if (!t)
        return;
    while (__atomic_load_n(&t->lookup_refs, __ATOMIC_ACQUIRE) ||
           __atomic_load_n(&t->exit_switch_pending, __ATOMIC_ACQUIRE))
        sched_yield();
    pidns_unregister(t->pid_ns, t->pid);
    pidns_put(t->pid_ns);
    if (t->child_ns)
        pidns_put(t->child_ns);
    if (t->mnt_ns)
        mnt_ns_put(t->mnt_ns);
    if (t->mm) {
        mm_put(t->mm);
        t->mm = NULL;
    }
    if (t->fds) {
        fs_fd_table_put(t->fds);
        t->fds = NULL;
    }
    if (t->fork_frame) {
        kfree(t->fork_frame);
        t->fork_frame = NULL;
    }
    if (t->stack_alloc) {
        stack = phys_to_page(__pa(t->stack_alloc));
        free_pages(stack, TASK_STACK_ORDER);
    }
    kfree(t);
}

static void orphan_reaper_main(void *arg)
{
    (void)arg;
    for (;;) {
        struct task *child = NULL;
        struct task *pos;
        u64 flags = spin_lock_irqsave(&sched_lock);

        list_for_each_entry(pos, &orphan_reaper->children, child_node) {
            if (pos->state != TASK_ZOMBIE)
                continue;
            child = pos;
            list_del_init(&child->child_node);
            list_del_init(&child->all_node);
            break;
        }
        if (!child) {
            orphan_reaper->state = TASK_BLOCKED;
            dequeue(orphan_reaper);
            need_resched = 1;
        }
        spin_unlock_irqrestore(&sched_lock, flags);
        if (child)
            reap_task(child);
        else
            schedule();
    }
}

void sched_discard_task(struct task *task)
{
    u64 flags;

    if (!task)
        return;
    flags = spin_lock_irqsave(&sched_lock);
    if (task->state != TASK_BLOCKED || !list_empty(&task->run_node))
        panic("sched_discard_task: task is runnable");
    list_del_init(&task->child_node);
    list_del_init(&task->all_node);
    spin_unlock_irqrestore(&sched_lock, flags);
    reap_task(task);
}

int sched_wait_nowait(pid_t pid, int *status)
{
    struct task *self;
    struct task *pos;
    struct task *child = NULL;
    int found = -1;
    int code = 0;
    bool has_child = false;
    u64 flags;

    if (!percpu_ready())
        return -ESRCH;
    self = current;
    if (!self)
        return -ESRCH;
    flags = spin_lock_irqsave(&sched_lock);
    list_for_each_entry(pos, &self->children, child_node) {
        if (pid > 0 && pos->pid != pid)
            continue;
        has_child = true;
        if (pos->state != TASK_ZOMBIE)
            continue;
        child = pos;
        found = pos->pid;
        code = pos->exit_code;
        list_del_init(&pos->child_node);
        list_del_init(&pos->all_node);
        break;
    }
    spin_unlock_irqrestore(&sched_lock, flags);
    if (child) {
        if (self->pid_ns)
            found = pidns_to_local(self->pid_ns, found);
        reap_task(child);
        if (status)
            *status = code;
        return found;
    }
    return has_child ? 0 : -ECHILD;
}

int sched_wait(pid_t pid, int *status)
{
    if (!percpu_ready())
        return -ESRCH;
    for (;;) {
        struct task *child = NULL;
        struct task *pos;
        struct task *self = current;
        pid_t found = -1;
        int code = 0;
        bool has_child = false;
        u64 flags;

        if (!self)
            return -ESRCH;
        if (task_is_idle(self))
            panic("sched_wait from idle");
        flags = spin_lock_irqsave(&sched_lock);
        list_for_each_entry(pos, &self->children, child_node) {
            if (pid > 0 && pos->pid != pid)
                continue;
            has_child = true;
            if (pos->state != TASK_ZOMBIE)
                continue;
            child = pos;
            found = pos->pid;
            code = pos->exit_code;
            list_del_init(&pos->child_node);
            list_del_init(&pos->all_node);
            break;
        }
        if (child) {
            self->sig_pending |= 1u << (FX_SIGCHLD - 1);
            spin_unlock_irqrestore(&sched_lock, flags);
            if (self->pid_ns)
                found = pidns_to_local(self->pid_ns, found);
            reap_task(child);
            if (status)
                *status = code;
            return found;
        }
        if (!has_child) {
            spin_unlock_irqrestore(&sched_lock, flags);
            return -ECHILD;
        }
        self->last_run_tsc = read_tsc();
        self->state = TASK_BLOCKED;
        dequeue(self);
        need_resched = 1;
        spin_unlock_irqrestore(&sched_lock, flags);
        schedule();
    }
}

bool sched_has_children(void)
{
    struct task *self = current;
    bool has_children;
    u64 flags;

    if (!self)
        return false;
    flags = spin_lock_irqsave(&sched_lock);
    has_children = !list_empty(&self->children);
    spin_unlock_irqrestore(&sched_lock, flags);
    return has_children;
}

int sched_thread_ids(pid_t tgid, pid_t *out, int max)
{
    struct task *t;
    int n = 0;
    u64 flags = spin_lock_irqsave(&sched_lock);

    if (max < 0)
        max = 0;
    list_for_each_entry(t, &all_tasks, all_node) {
        if (t->tgid != tgid || t->state == TASK_DEAD || t->state == TASK_ZOMBIE)
            continue;
        if (out && n < max)
            out[n] = t->pid;
        n++;
    }
    spin_unlock_irqrestore(&sched_lock, flags);
    if (!out)
        return n;
    if (n > max)
        n = max;
    for (int i = 1; i < n; i++) {
        pid_t v = out[i];
        int j = i - 1;

        while (j >= 0 && out[j] > v) {
            out[j + 1] = out[j];
            j--;
        }
        out[j + 1] = v;
    }
    return n;
}

bool sched_is_thread(pid_t tgid, pid_t tid)
{
    struct task *t;
    bool ok = false;
    u64 flags = spin_lock_irqsave(&sched_lock);

    list_for_each_entry(t, &all_tasks, all_node) {
        if (t->pid == tid && t->tgid == tgid &&
            t->state != TASK_DEAD && t->state != TASK_ZOMBIE) {
            ok = true;
            break;
        }
    }
    spin_unlock_irqrestore(&sched_lock, flags);
    return ok;
}

struct task *sched_find_task(pid_t pid)
{
    struct task *pos;

    u64 flags = spin_lock_irqsave(&sched_lock);

    list_for_each_entry(pos, &all_tasks, all_node) {
        if (pos->pid == pid && pos->state != TASK_ZOMBIE &&
            pos->state != TASK_DEAD) {
            pos->lookup_refs++;
            spin_unlock_irqrestore(&sched_lock, flags);
            return pos;
        }
    }
    spin_unlock_irqrestore(&sched_lock, flags);
    return NULL;
}

void sched_put_task(struct task *task)
{
    if (task)
        __atomic_sub_fetch(&task->lookup_refs, 1, __ATOMIC_RELEASE);
}

void sched_kill(struct task *t, int sig)
{
    u64 flags;

    if (!t || sig <= 0 || sig > 31)
        return;
    flags = spin_lock_irqsave(&sched_lock);
    if (t->state != TASK_ZOMBIE && t->state != TASK_DEAD) {
        t->sig_pending |= 1u << (u32)(sig - 1);
        if (t->state == TASK_BLOCKED)
            task_wake_locked(t);
    }
    spin_unlock_irqrestore(&sched_lock, flags);
}

void sched_exit(int code)
{
    struct task *t = current;
    struct mm_struct *mm;
    u64 flags;

    if (!t)
        panic("sched_exit without current");
    futex_robust_exit(t);
    if (t->fds) {
        struct freax_fd *fds = t->fds;

        t->fds = NULL;
        fs_fd_table_put(fds);
    }
    if (t->vfork_done) {
        void *d = t->vfork_done;

        t->vfork_done = NULL;
        __atomic_store_n((u32 *)d, 1u, __ATOMIC_RELEASE);
    }
    if (t->clear_child_tid && t->mm) {
        u32 zero = 0;

        copy_to_user((void *)(uintptr_t)t->clear_child_tid, &zero, sizeof(zero));
        futex_wake(t->mm, t->clear_child_tid, 1, false);
        t->clear_child_tid = 0;
    }
    flags = spin_lock_irqsave(&sched_lock);
    t->exit_code = code;
    t->state = TASK_ZOMBIE;
    t->exit_switch_pending = true;
    dequeue(t);
    mm = t->mm;
    trace_add(2, (u32)t->pid, mm ? mm->refcount : 0);
    t->mm = NULL;
    t->active_mm = NULL;
    adopt_children_locked(t);
    if (t != orphan_reaper &&
        (!(t->flags & TF_USER) ||
         (idle_tasks[0] && t->ppid == idle_tasks[0]->pid))) {
        list_move_tail(&t->child_node, &orphan_reaper->children);
        t->ppid = orphan_reaper->pid;
    }
    wake_parent_locked(t);
    need_resched = 1;
    spin_unlock_irqrestore(&sched_lock, flags);
    mnt_ns_put(t->mnt_ns);
    t->mnt_ns = NULL;
    if (t->child_ns) {
        pidns_put(t->child_ns);
        t->child_ns = NULL;
    }
    {
        struct task *pos;
        bool last_in_group = true;
        u64 f3 = spin_lock_irqsave(&sched_lock);

        list_for_each_entry(pos, &all_tasks, all_node) {
            if (pos == t || pos->tgid != t->tgid)
                continue;
            if (pos->state == TASK_ZOMBIE || pos->state == TASK_DEAD)
                continue;
            last_in_group = false;
            break;
        }
        spin_unlock_irqrestore(&sched_lock, f3);
        if (last_in_group)
            sys_socket_release_pid(t->tgid);
    }
    mm_switch(mm_kernel());
    if (mm)
        mm_put(mm);
    for (int attempt = 0; ; attempt++) {
        u64 f2;

        if (in_schedule) {
            pr_err("sched_exit: stale in_schedule pid=%d cpu=%u attempt=%d\n",
                   (int)t->pid, percpu_ready() ? percpu_cpu_id() : 0,
                   attempt);
            in_schedule = 0;
        }
        f2 = spin_lock_irqsave(&sched_lock);
        t->state = TASK_ZOMBIE;
        if (!list_empty(&t->run_node))
            list_del_init(&t->run_node);
        spin_unlock_irqrestore(&sched_lock, f2);
        schedule();
        pr_err("sched_exit: schedule returned pid=%d cpu=%u state=%u ins=%u attempt=%d\n",
               (int)t->pid, percpu_ready() ? percpu_cpu_id() : 0,
               (unsigned)t->state, (unsigned)in_schedule, attempt);
    }
}

void sched_exit_group(int code)
{
    struct task *t;
    struct task *self = current;
    u64 flags;
    pid_t tgid = self ? self->tgid : 0;

    if (!self)
        panic("sched_exit_group without current");
    flags = spin_lock_irqsave(&sched_lock);
    list_for_each_entry(t, &all_tasks, all_node) {
        if (t == self || t->tgid != tgid)
            continue;
        if (t->state == TASK_ZOMBIE || t->state == TASK_DEAD)
            continue;
        t->sig_pending |= 1u << (u32)(FX_SIGKILL - 1);
        if (t->state == TASK_BLOCKED)
            task_wake_locked(t);
    }
    spin_unlock_irqrestore(&sched_lock, flags);
    sched_exit(code);
}

void kthread_exit(void)
{
    sched_exit(0);
}

struct task_snapshot {
    pid_t pid;
    pid_t ppid;
    u32 state;
    u32 prio;
    u64 vruntime;
    u32 cpu;
    u64 sysno;
    u64 arg0;
    u64 rip;
    char name[TASK_NAME_LEN];
};

static bool sched_next_snapshot(pid_t *cursor, struct task_snapshot *snapshot)
{
    struct task *t;
    struct task *next = NULL;
    u64 flags = spin_lock_irqsave(&sched_lock);

    list_for_each_entry(t, &all_tasks, all_node) {
        if (t->pid > *cursor && (!next || t->pid < next->pid))
            next = t;
    }
    if (next) {
        snapshot->pid = next->pid;
        snapshot->ppid = next->ppid;
        snapshot->state = next->state;
        snapshot->prio = next->prio;
        snapshot->vruntime = next->vruntime;
        snapshot->cpu = next->cpu;
        snapshot->sysno = next->dbg_sysno;
        snapshot->arg0 = next->dbg_a0;
        snapshot->rip = next->dbg_rip;
        strlcpy(snapshot->name, next->name, sizeof(snapshot->name));
        *cursor = next->pid;
    }
    spin_unlock_irqrestore(&sched_lock, flags);
    return next != NULL;
}

int sched_task_lines(char *buf, usize cap)
{
    usize used = 0;
    const char *state[] = { "READY", "RUN", "BLOCK", "DEAD" };
    struct task_snapshot t;
    pid_t cursor = 0;

    if (!buf || !cap)
        return -EINVAL;
    while (sched_next_snapshot(&cursor, &t)) {
        int n = snprintf(buf + used, cap - used,
                         "%d %d %s %s cpu=%u sys=%lu a0=%lx rip=%lx\n",
                         t.pid, t.ppid, state[t.state & 3], t.name, t.cpu,
                         (unsigned long)t.sysno, (unsigned long)t.arg0,
                         (unsigned long)t.rip);

        if (n <= 0 || used + (usize)n >= cap)
            break;
        used += (usize)n;
    }
    return (int)used;
}

void sched_dump(void)
{
    struct task_snapshot t;
    pid_t cursor = 0;
    const char *state[] = { "READY", "RUN", "BLOCK", "DEAD" };

    pr_info("pid  ppid state  prio  vruntime  name\n");
    while (sched_next_snapshot(&cursor, &t)) {
        pr_info("%-4d %-4d %-6s %-5u %-9lu %s\n", t.pid, t.ppid,
                state[t.state & 3], t.prio, t.vruntime, t.name);
    }
}

u32 sched_task_count(void)
{
    u32 n = 0;
    struct task *t;
    u64 flags = spin_lock_irqsave(&sched_lock);

    list_for_each_entry(t, &all_tasks, all_node)
        n++;
    spin_unlock_irqrestore(&sched_lock, flags);
    return n;
}

bool sched_test_fd_tables_valid(void)
{
    struct task *t;
    u64 flags = spin_lock_irqsave(&sched_lock);
    bool valid = true;

    list_for_each_entry(t, &all_tasks, all_node)
        if (!t->fds)
            valid = false;
    list_for_each_entry(t, &run_queue, run_node)
        if (!t->fds)
            valid = false;
    spin_unlock_irqrestore(&sched_lock, flags);
    return valid;
}

u64 sched_switch_count(void)
{
    return nr_switches;
}

u64 sched_fake_yield_count(void)
{
    return fake_yield;
}

u64 sched_yield_count(void)
{
    return yield_calls;
}

void sched_debug_user_tasks(void)
{
    struct task *t;
    u64 flags = spin_lock_irqsave(&sched_lock);
    u32 cpus = smp_cpus_online();

    for (u32 c = 0; c < cpus && c < PERCPU_MAX_CPUS; c++) {
        struct task *cur = *per_cpu_ptr(cur_task, c);
        struct list_head *rq = per_cpu_ptr(run_queue_head, c);
        int nrq = 0;

        list_for_each_entry(t, rq, run_node)
            nrq++;
        u32 pc = *per_cpu_ptr(preempt_count, c);
        pr_err("[cpu] %u cur=%d name=%s st=%u nrq=%d pc=%u nr=%u iq=%lu pp=%lu si=%lu sn=%lu lv=%lu\n", c,
               cur ? cur->pid : -1, cur ? cur->name : "?",
               cur ? cur->state : 0, nrq, pc, sched_dbg_need_resched(c),
               (unsigned long)sched_dbg_counter(c, 0),
               (unsigned long)sched_dbg_counter(c, 1),
               (unsigned long)sched_dbg_counter(c, 2),
               (unsigned long)sched_dbg_counter(c, 3),
               (unsigned long)sched_dbg_lv(c));
        {
            struct task *qt;
            int shown = 0;

            list_for_each_entry(qt, rq, run_node) {
                if (shown++ >= 4)
                    break;
                pr_err("[rq] c=%u pid=%d st=%u on=%d name=%s\n", c,
                       qt->pid, qt->state, qt->on_cpu ? 1 : 0, qt->name);
            }
        }
    }
    list_for_each_entry(t, &all_tasks, all_node) {
        if (!(t->flags & TF_USER) || t->state == TASK_ZOMBIE ||
            t->state == TASK_DEAD)
            continue;
        pr_err("[ut] pid=%d tgid=%d st=%u fl=%x cpu=%u on=%d vr=%lu tk=%lu sl=%u sys=%lu a0=%lx a1=%lx a2=%lx arp=%lx live=%lx cs=%lx name=%s\n",
               t->pid, t->tgid, t->state, t->flags, t->cpu, t->on_cpu ? 1 : 0,
               (unsigned long)t->vruntime, (unsigned long)t->ticks_used, t->slice,
               (unsigned long)t->dbg_sysno, (unsigned long)t->dbg_a0,
               (unsigned long)t->dbg_a1, (unsigned long)t->dbg_a2,
               (unsigned long)t->dbg_rip, (unsigned long)t->dbg_live_rip,
               (unsigned long)t->dbg_live_cs, t->name);
    }
    spin_unlock_irqrestore(&sched_lock, flags);
}

u64 sched_idle_ticks(void)
{
    return idle_ticks;
}
