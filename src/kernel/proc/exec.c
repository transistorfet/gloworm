
#include <stddef.h>
#include <string.h>
#include <sys/param.h>

#include <asm/addresses.h>

#include <kernel/mm/map.h>
#include <kernel/proc/exec.h>
#include <kernel/arch/context.h>
#include <kernel/proc/process.h>
#include <kernel/utils/strarray.h>


static int copy_exec_args(struct memory_map *map, virtual_address_t address_offset, struct iovec_iter *iter, struct string_array *argv, struct string_array *envp)
{
	int result;
	size_t position;

	position = iovec_iter_get_position(iter);
	if (position < envp->used + argv->used + sizeof(char **) * 2 + sizeof(int)) {
		log_info("not enough stack space allocated for exec() arguments");
		return -ENOMEM;
	}

	if (envp) {
		position -= envp->used;
		iovec_iter_set_position(iter, position);
		result = string_array_copy_to_iter(envp, address_offset + position, iter);
		if (result < 0) {
			return result;
		}
		map->envp = (const char *const *) (address_offset + position);
	} else {
		map->envp = NULL;
	}

	if (argv) {
		position -= argv->used;
		iovec_iter_set_position(iter, position);
		result = string_array_copy_to_iter(argv, address_offset + position, iter);
		if (result < 0) {
			return result;
		}
		map->argv = (const char *const *) (address_offset + position);
	} else {
		map->argv = NULL;
	}
	iovec_iter_set_position(iter, position);

	result = iovec_iter_push_back(iter, &map->envp, sizeof(char **));
	if (result < 0) {
		return result;
	}
	result = iovec_iter_push_back(iter, &map->argv, sizeof(char **));
	if (result < 0) {
		return result;
	}
	result = iovec_iter_push_back(iter, &argv->len, sizeof(int));
	if (result < 0) {
		return result;
	}

	position = iovec_iter_get_position(iter);
	return position;
}

int exec_initialize_stack_with_args(struct process *proc, virtual_address_t stack_pointer, void *entry, struct string_array *argv, struct string_array *envp)
{
	int result;
	struct kvec kvec[4];
	struct iovec_iter iter;
	virtual_address_t buffered_size = PAGE_SIZE;

	result = iovec_iter_load_pages_iter(proc->map, &iter, kvec, 4, stack_pointer - buffered_size, buffered_size, 1);
	if (result < 0) {
		return result;
	}

	iovec_iter_set_position(&iter, iter.length);
	if (result < 0) {
		return result;
	}

	result = copy_exec_args(proc->map, stack_pointer - buffered_size, &iter, argv, envp);
	if (result < 0) {
		return result;
	}
	stack_pointer = stack_pointer - buffered_size + result;

	arch_add_process_context(proc, (char *) stack_pointer, entry);

	return 0;
}

