
#ifndef _KERNEL_PROCESS_H
#define _KERNEL_PROCESS_H

#include <stddef.h>
#include <asm/context.h>
#include <kernel/syscall.h>
#include <kernel/mm/map.h>
#include <kernel/proc/timer.h>
#include <kernel/proc/signal.h>
#include <kernel/proc/filedesc.h>
#include <kernel/proc/scheduler.h>
#include <kernel/utils/queue.h>

#define INIT_PID			1

#define PB_BLOCK_CONDITIONS		0x00FF
#define PB_SYSCALL			0x0001
#define PB_WAITING			0x0002
#define PB_PAUSED			0x0004
#define PB_SELECT			0x0008
#define PB_ALARM_ON			0x0100
#define PB_DONT_SET_RETURN_VAL		0x0200

#define PROC_IS_RUNNING(proc)		((proc)->state == PS_RUNNING || (proc)->state == PS_RESUMING)

typedef enum {
	PS_RUNNING,
	PS_RESUMING,
	PS_BLOCKED,
	PS_STOPPED,
	PS_EXITED,
} proc_state_t;


#define PROC_DEFAULT_UMASK	022

struct vnode;
struct process;

struct process {
	/// The value that will be returned to the user process when the kernel returns
	uintptr_t return_value;
	uintptr_t signal_pending;
	/// Architecture-specific task state
	struct arch_task_info task_info;

	short slotnum;
	struct queue_node run_node;

	int state;
	pid_t tid;
	pid_t tgid;
	pid_t pid;
	pid_t parent;
	pid_t pgid;
	pid_t session;

	uint32_t bits;
	int exitcode;
	int wait_events;
	wait_check_t wait_check;
	struct syscall_record blocked_call;
	struct timer timer;
	struct signal_data signals;

	time_t start_time;
	clock_t user_time;
	clock_t sys_time;

	uid_t uid;
	mode_t umask;
	device_t ctty;
	struct vnode *cwd;
	struct fd_table *fd_table;
	struct memory_map *map;
};

struct process_iter {
	// NOTE this is used by procfs as part of the file position, so
	// this should not be made bigger without also changing procfs
	short slotnum;
};

void init_proc(void);
int new_proc(pid_t pid, uid_t uid, struct process **result);
struct process *get_proc(pid_t pid);
int reset_proc(struct process *proc);
int close_proc(struct process *proc);
void cleanup_proc(struct process *proc);
struct process *find_exited_child(pid_t parent, pid_t child);
int set_proc_alarm(struct process *proc, uint32_t seconds);

void proc_iter_start(struct process_iter *iter);
struct process *proc_iter_next(struct process_iter *iter);

#endif
