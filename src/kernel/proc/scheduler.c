
#include <errno.h>
#include <bits/macros.h>

#include <asm/irqs.h>
#include <kernel/api.h>
#include <kernel/time.h>
#include <kernel/printk.h>
#include <kernel/arch/context.h>
#include <kernel/proc/init.h>
#include <kernel/proc/process.h>
#include <kernel/proc/scheduler.h>
#include <kernel/utils/queue.h>
#include <kernel/utils/macros.h>


// Info for Current Running Process (accessed by syscall interface)
void *kernel_stack;
void *kernel_stack_backup;
int need_reschedule;
int kernel_reentries;
nanos_t next_reschedule_time;
struct process *idle_proc;
struct process *current_proc;
struct process *previous_proc;
struct syscall_record *current_syscall;

static struct queue run_queue;
static struct queue blocked_queue;

void init_scheduler(void)
{
	need_reschedule = 1;
	next_reschedule_time = 0;
	kernel_reentries = 1;
	current_proc = NULL;
	previous_proc = NULL;

	_queue_init(&run_queue);
	_queue_init(&blocked_queue);

	idle_proc = create_idle_thread();
	if (!idle_proc) {
		panic("eternal slumber\n");
	}
	_queue_remove(&run_queue, &idle_proc->run_node);
}

void insert_proc(struct process *proc)
{
	_queue_insert(&run_queue, &proc->run_node);
}

void exit_proc(struct process *proc, int status)
{
	short orphans;
	short saved_status;

	if (proc->state == PS_EXITED) {
		return;
	}

	LOCK(saved_status);
	if (proc->state == PS_BLOCKED) {
		_queue_remove(&blocked_queue, &proc->run_node);
	} else {
		_queue_remove(&run_queue, &proc->run_node);
	}

	proc->state = PS_EXITED;
	proc->exitcode = status;

	orphans = close_proc(proc);
	if (orphans) {
		resume_waiting_parent(get_proc(1));
	}
	need_reschedule = 1;
	UNLOCK(saved_status);

	resume_waiting_parent(proc);
}

void stop_proc(struct process *proc)
{
	short saved_status;

	LOCK(saved_status);
	if (proc->state == PS_EXITED || proc->state == PS_STOPPED) {
		UNLOCK(saved_status);
		return;
	} else if (proc->state == PS_RUNNING || proc->state == PS_RESUMING) {
		_queue_remove(&run_queue, &proc->run_node);
	} else if (proc->state == PS_BLOCKED) {
		_queue_remove(&blocked_queue, &proc->run_node);
	}
	proc->state = PS_STOPPED;
	need_reschedule = 1;
	UNLOCK(saved_status);
}

void suspend_proc(struct process *proc, int flags)
{
	short saved_status;

	LOCK(saved_status);
	if (proc->state != PS_RUNNING) {
		UNLOCK(saved_status);
		return;
	}

	_queue_remove(&run_queue, &proc->run_node);
	_queue_insert(&blocked_queue, &proc->run_node);
	proc->state = PS_BLOCKED;
	proc->bits |= (flags & PB_BLOCK_CONDITIONS);
	need_reschedule = 1;
	UNLOCK(saved_status);
}

void resume_proc(struct process *proc)
{
	short saved_status;

	LOCK(saved_status);
	if (proc->state == PS_RUNNING || proc->state == PS_RESUMING || proc->state == PS_EXITED) {
		UNLOCK(saved_status);
		return;
	} else if (proc->state == PS_BLOCKED) {
		_queue_remove(&blocked_queue, &proc->run_node);
	}
	_queue_insert(&run_queue, &proc->run_node);
	proc->state = PS_RESUMING;
	proc->wait_events = 0;
	proc->wait_check = NULL;
	UNLOCK(saved_status);
}

void resume_proc_without_restart(struct process *proc)
{
	resume_proc(proc);
	proc->state = PS_RUNNING;
	reschedule_proc_to_now(proc);
}



void resume_waiting_parent(struct process *proc)
{
	struct process *parent;

	parent = get_proc(proc->parent);
	if (parent->state == PS_BLOCKED && (parent->bits & PB_WAITING)) {
		resume_proc(parent);
	}
}

void resume_blocked_procs(int events, struct vnode *vnode, device_t rdev)
{
	short saved_status;
	struct process *proc;
	struct queue_node *cur, *next;

	LOCK(saved_status);
	cur = _queue_head(&blocked_queue);
	for (; cur; cur = next) {
		next = _queue_next(cur);
		proc = container_of(struct process, cur, run_node);
		UNLOCK(saved_status);
		if (proc->wait_check && (events & proc->wait_events) && proc->wait_check(proc, events, vnode, rdev)) {
			resume_proc(proc);
		}
		LOCK(saved_status);
	}
	UNLOCK(saved_status);
}

void suspend_syscall(struct process *proc, int proc_flags, int events, wait_check_t wait_check, struct syscall_record *syscall)
{
	short saved_status;

	LOCK(saved_status);
	suspend_proc(proc, PB_SYSCALL | proc_flags);
	proc->wait_events = events;
	proc->wait_check = wait_check;
	proc->blocked_call = *syscall;
	UNLOCK(saved_status);
}

void cancel_syscall(struct process *proc)
{
	short saved_status;

	LOCK(saved_status);
	if (proc->state == PS_BLOCKED) {
		resume_proc(proc);
	}
	if (proc->state == PS_RESUMING) {
		proc->state = PS_RUNNING;
	}
	proc->bits &= ~((uint16_t) PB_BLOCK_CONDITIONS);
	set_proc_return_value(proc, -EINTR);
	proc->bits |= PB_DONT_SET_RETURN_VAL;
	UNLOCK(saved_status);
}

static int syscall_wait_check(struct process *proc, __unused int events, struct vnode *vnode, device_t rdev)
{
	int fd;

	fd = proc->blocked_call.arg1;
	return (vnode && proc->fd_table->files[fd]->vnode == vnode) || (rdev && proc->fd_table->files[fd]->vnode->rdev == rdev);
}

void suspend_current_syscall(int events)
{
	suspend_syscall(current_proc, PB_SYSCALL, events, syscall_wait_check, current_syscall);
}

void restart_current_syscall(void)
{
	short saved_status;

	if (current_proc->bits & PB_SYSCALL) {
		LOCK(saved_status);
		current_proc->bits &= ~PB_SYSCALL;
		current_syscall = &current_proc->blocked_call;
		UNLOCK(saved_status);

		do_syscall();
	}
}

inline void set_proc_return_value(struct process *proc, int ret)
{
	proc->return_value = ret;
}

void return_to_current_proc(int ret)
{
	if (current_proc->bits & PB_DONT_SET_RETURN_VAL) {
		current_proc->bits &= ~PB_DONT_SET_RETURN_VAL;
	} else if (current_proc->state == PS_RUNNING) {
		// If the process is still in the ready state, then set the return value in the process's context
		set_proc_return_value(current_proc, ret);
	}
}


void check_reschedule(nanos_t uptime)
{
	if (uptime > next_reschedule_time) {
		next_reschedule_time = uptime + CONFIG_RESCHEDULE_PERIOD_MS * 1000 * 1000;
		need_reschedule = 1;
	}
}

void request_reschedule(void)
{
	need_reschedule = 1;
}

void reschedule_proc_to_now(struct process *proc)
{
	short saved_status;

	LOCK(saved_status);
	if (proc == current_proc || !PROC_IS_RUNNING(proc) || !PROC_IS_RUNNING(current_proc)) {
		UNLOCK(saved_status);
		return;
	}

	_queue_remove(&run_queue, &proc->run_node);
	_queue_insert_after(&run_queue, &proc->run_node, &current_proc->run_node);
	UNLOCK(saved_status);
}

void schedule(void)
{
	short saved_status;
	struct process *next;
	struct queue_node *node;

	LOCK(saved_status);
	need_reschedule = 0;
	if (!current_proc || !PROC_IS_RUNNING(current_proc) || !_queue_next(&current_proc->run_node)) {
		node = _queue_head(&run_queue);
	} else {
		node = _queue_next(&current_proc->run_node);
	}

	if (node) {
		next = container_of(struct process, node, run_node);
	} else {
		// No processes to run, so run the idle process
		next = idle_proc;
	}

	// Switch the current process
	current_proc = next;
	next_reschedule_time = get_monotonic_uptime() + CONFIG_RESCHEDULE_PERIOD_MS * 1000 * 1000;

	if (current_proc != previous_proc) {
		arch_extended_switch_context(previous_proc, current_proc);
	}
	UNLOCK(saved_status);

	#if defined(CONFIG_DEBUG_LEDS)
	debug_leds_toggle(DBGLED3);
	#endif

	// Restart the new process's the last system call
	if (current_proc->state == PS_RESUMING) {
		current_proc->state = PS_RUNNING;
		restart_current_syscall();
	}
}

__attribute__((noreturn)) void begin_multitasking(void)
{
	need_reschedule = 1;

	// Start Multitasking
	GOTO_LABEL("restore_context");
	__builtin_unreachable();
}

