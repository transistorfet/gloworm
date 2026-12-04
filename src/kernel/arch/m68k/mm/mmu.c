
#include <errno.h>
#include <string.h>

#include <asm/mmu.h>
#include <kernel/mm/pages.h>
#include <kernel/printk.h>


#define TABLE_INDEX(vaddr, bits) \
	( ((vaddr) >> (bits)) & ((1U << MMU_TABLE_ADDR_BITS) - 1) )


static inline int init_mmu_table(mmu_descriptor_t *root_table)
{
	memset(root_table, '\0', sizeof(mmu_table_t));
	return 0;
}


int init_mmu(mmu_descriptor_t *supervisor_table)
{
	uint32_t tt = 0;
	uint32_t tcr = 0;
	struct mmu_root_pointer root_pointer;

	MMU_MOVE_TO_TT0(tt);
	MMU_MOVE_TO_TT1(tt);

	root_pointer.limit = 0x7fff;
	root_pointer.status = MMU_DT_TABLE;
	root_pointer.table = (uint32_t) supervisor_table;
	MMU_MOVE_TO_SRP(root_pointer);
	MMU_MOVE_TO_CRP(root_pointer);

	for (short i = 0; i < MMU_TABLE_LEVELS; i++) {
		tcr = (tcr >> 4) | (MMU_TABLE_ADDR_BITS << 12);
	}

	tcr =	tcr |
		MMU_TC_ENABLE |
		MMU_TC_SRE |
		(PAGE_ADDR_BITS << MMU_TC_PAGE_SIZE_SHIFT) |
		(MMU_TABLE_INITIAL_SHIFT << MMU_TC_INITIAL_SHIFT);

	log_debug("mmu: setting TCR to %x\n", tcr);

	MMU_MOVE_TO_TCR(tcr);

	tcr = 0;
	MMU_MOVE_FROM_TCR(tcr);
	log_debug("mmu: read back TCR of %x\n", tcr);
	return 0;
}

mmu_descriptor_t *mmu_table_alloc(void)
{
	mmu_descriptor_t *root_table;

	root_table = (mmu_descriptor_t *) page_alloc(PAGE_SIZE, PAGE_F_SUPERVISOR);
	init_mmu_table(root_table);

	return root_table;
}

void mmu_table_free_inner(mmu_descriptor_t *table, uint8_t bits)
{
	for (uint32_t i = 0; i < MMU_TABLE_SIZE; i++) {
		switch (MMU_DT(table[i])) {
			case MMU_DT_PAGE_DESCRIPTOR:
				// TODO how do you know if it's a WINDOW or an actual page?
				//printk("%x: %d\n", MMU_TABLE_ADDRESS(table[i]), page_get_ref_single(MMU_TABLE_ADDRESS(table[i])));
				page_free(MMU_TABLE_ADDRESS(table[i]), 1U << bits);
				break;
			case MMU_DT_TABLE_SHORT:
			case MMU_DT_TABLE_LONG:
				mmu_table_free_inner((mmu_descriptor_t *) MMU_TABLE_ADDRESS(table[i]), bits - MMU_TABLE_ADDR_BITS);
				break;
			default:
				break;
		}
	}
	//printk("%x: %d\n", table, page_get_ref_single(table));
	page_free((physical_address_t) table, PAGE_SIZE);
}

void mmu_table_free(mmu_descriptor_t *root_table)
{
	uint8_t bits = 32 - MMU_TABLE_INITIAL_SHIFT - MMU_TABLE_ADDR_BITS;
	mmu_table_free_inner(root_table, bits);
}


#define GET_TABLE_CREATE_IF_NEEDED		0x01
#define GET_TABLE_RETURN_ANY_SIZE		0x02

struct get_table_result {
	mmu_descriptor_t *table;
	uint8_t bits;
};

static inline int get_table(mmu_descriptor_t *root_table, virtual_address_t virtual_addr, size_t length, int flags, struct get_table_result *result)
{
	int i;
	char create_if_needed;
	char request_covers_whole_chunk;
	mmu_descriptor_t *table, *next_table;
	uint8_t bits = 32 - MMU_TABLE_INITIAL_SHIFT - MMU_TABLE_ADDR_BITS;

	create_if_needed = flags & GET_TABLE_CREATE_IF_NEEDED;

	table = root_table;
	while (1) {
		i = TABLE_INDEX(virtual_addr, bits);
		//printk("%08x: bits %d, i %d, table: %x\n", virtual_addr, bits, i, table);

		request_covers_whole_chunk = (virtual_addr & ((1U << bits) - 1)) == 0 && length >= (1U << (size_t) bits);

		if (MMU_DT(table[i]) == MMU_DT_PAGE_DESCRIPTOR) {
			result->bits = bits;
			if (!request_covers_whole_chunk && !(flags & GET_TABLE_RETURN_ANY_SIZE)) {
				// There's an early termination page descriptor entry, but we're only mapping a virtual address that's within this single page
				// instead of mapping the whole page, which is an error
				result->table = NULL;
				return -EEXIST;
			} else {
				result->table = table;
				return 0;
			}
		} else if (MMU_DT(table[i]) == MMU_DT_INVALID && (bits <= PAGE_ADDR_BITS || (request_covers_whole_chunk && (flags & GET_TABLE_RETURN_ANY_SIZE)))) {
			result->table = table;
			result->bits = bits;
			return 0;
		} else {
			if (MMU_DT(table[i]) == MMU_DT_INVALID) {
				if (create_if_needed) {
					// Create a new table since one hasn't already been created yet
					next_table = (mmu_descriptor_t *) page_alloc(PAGE_SIZE, PAGE_F_USER);
					init_mmu_table(next_table);

					//printk("set new table %x [table: %x, i: %d, bits: %d]\n", next_table, table, i, bits);
					// Set the previous level's table with the address of the newly allocated page
					table[i] = (physical_address_t) MMU_TABLE_DESCRIPTOR(next_table, MMU_DT_TABLE);
				} else {
					result->table = NULL;
					result->bits = bits;
					return -ENOENT;
				}
			}
			//printk("descending into %x [table: %x, i: %d, bits: %d]\n", next_table, table, i, bits);
			table = (mmu_descriptor_t *) MMU_TABLE_ADDRESS(table[i]);

			// Decend one level into the next table
			bits -= MMU_TABLE_ADDR_BITS;
		}
	}
	result->table = NULL;
	result->bits = 0;
	return -ENOENT;
}

/// Modify the MMU tables according to the flags
///
/// A memory area starting at `virtual_addr` that is `length` in size will either be added or
/// removed from the MMU table tree that starts at `root_table`.
///
/// NOTE: The virtual address and length are assumed to be rounded to the nearest PAGE_SIZE
/// and the length is not past the end of the valid address space (no overflow).  They must
/// be validated before calling this function
int mmu_table_map(mmu_descriptor_t *root_table, virtual_address_t virtual_addr, size_t length, int flags)
{
	int error;
	uint32_t i;
	uint16_t status;
	int get_table_flags;
	physical_address_t physical_addr;
	struct get_table_result result = { NULL, 0 };

	// NOTE: the virtual_addr and length are assumed to be correct.  The checks are only performed
	// once in memory_map_mmap() before the map is altered

	get_table_flags = GET_TABLE_CREATE_IF_NEEDED | (((flags & MMU_FLAG_TYPE) == MMU_TYPE_FIXED) ? GET_TABLE_RETURN_ANY_SIZE : 0);

	// Force a table update in the first iteration
	i = MMU_TABLE_SIZE;

	for (; length > 0; i++) {
		// If we've reached the end of the current table, then ascend one level
		if (i + 1 >= MMU_TABLE_SIZE || (result.table && length < 1U << result.bits)) {
			error = get_table(root_table, virtual_addr, length, get_table_flags, &result);
			if (error < 0) {
				return error;
			}
		}

		i = TABLE_INDEX(virtual_addr, result.bits);

		status = 0;
		if (flags & MMU_FLAG_NOCACHE) {
			status |= MMU_STATUS_DESC_CI;
		}
		//if (flags & MMU_FLAG_SUPERVISOR) {
		//	status |= MMU_STATUS_DESC_S;
		//}
		if (!(flags & MMU_FLAG_WRITE)) {
			status |= MMU_STATUS_DESC_WP;
		}

		// Determine which address to map to
		switch (flags & MMU_FLAG_OP) {
			case MMU_OP_MAP: {
				// If there's an existing page allocated, and we're not unmapping, then raise an error
				if (MMU_TABLE_ADDRESS(result.table[i]) != 0) {
					return -EEXIST;
				}

				switch (flags & MMU_FLAG_TYPE) {
					case MMU_TYPE_UNALLOCATED: {
						physical_addr = 0;
						break;
					}
					case MMU_TYPE_FIXED: {
						physical_addr = ((physical_address_t) virtual_addr);
						status |= MMU_DT_PAGE_DESCRIPTOR;
						break;
					}
					case MMU_TYPE_PREALLOCATED: {
						physical_addr = (physical_address_t) page_alloc(PAGE_SIZE, PAGE_F_USER);
						status |= MMU_DT_PAGE_DESCRIPTOR;
						break;
					}
					default: {
						return -EINVAL;
					}
				}
				break;
			}
			case MMU_OP_UNMAP: {
				if (MMU_TABLE_ADDRESS(result.table[i]) != 0 && (flags & MMU_FLAG_TYPE) != MMU_TYPE_FIXED) {
					page_free(MMU_TABLE_ADDRESS(result.table[i]), PAGE_SIZE);
				}
				physical_addr = 0;
				break;
			}
			default: {
				return -EINVAL;
			}
		}

		// Set the descriptor in the current table
		result.table[i] = MMU_TABLE_DESCRIPTOR(physical_addr, status);
		//printk("%08x: %08x (%x) [table: %x, i: %d]\n", virtual_addr, MMU_TABLE_ADDRESS(result.table[i]), MMU_TABLE_STATUS(result.table[i]), result.table, i);

		// Advance to the next address
		if (length < 1U << result.bits) {
			panic("attempted to allocate too much memory: length=%d but table is %d\n", length, 1U << result.bits);
		}
		length -= 1U << result.bits;
		virtual_addr = (((virtual_address_t) virtual_addr) + (1U << result.bits));
	}

	return 0;
}

/// Copy a range of an MMU table into another
///
/// A memory area starting at `virtual_addr` that is `length` in size will be copied, and
/// page refcounts incremented, from `src_table` to `dest_table`.  The virtual address must
/// be the same in both tables.
///
/// NOTE: The virtual address and length are assumed to be rounded to the nearest PAGE_SIZE
/// and the length is not past the end of the valid address space (no overflow).  They must
/// be validated before calling this function
int mmu_table_copy(mmu_descriptor_t *dest_table, mmu_descriptor_t *src_table, virtual_address_t virtual_addr, size_t length, int flags)
{
	int error;
	uint32_t i;
	int get_table_flags;
	int additional_status = 0;
	struct get_table_result src_result, dest_result;

	// NOTE: the virtual_addr and length are assumed to be correct.  The checks are only performed
	// once in memory_map_mmap() before the map is altered

	if (flags & MMU_FLAG_COPY_ON_WRITE && (((flags & MMU_FLAG_TYPE) != MMU_TYPE_FIXED))) {
		additional_status |= MMU_STATUS_DESC_WP;
	}

	get_table_flags = GET_TABLE_CREATE_IF_NEEDED | (((flags & MMU_FLAG_TYPE) == MMU_TYPE_FIXED) ? GET_TABLE_RETURN_ANY_SIZE : 0);

	// Force a table update in the first iteration
	i = MMU_TABLE_SIZE;

	for (; length > 0; i++) {
		// If we've reached the end of the current table, then ascend one level
		if (i + 1 >= MMU_TABLE_SIZE || length < (1U << src_result.bits)) {
			error = get_table(src_table, virtual_addr, length, get_table_flags, &src_result);
			if (error < 0) {
				return error;
			}

			error = get_table(dest_table, virtual_addr, length, get_table_flags, &dest_result);
			if (error < 0) {
				return error;
			}

			if (src_result.bits != dest_result.bits) {
				log_debug("mmu_table_copy: source page size (%d) doesn't match destination page size (%d)\n", 1U << src_result.bits, 1U << dest_result.bits);
				return -EFAULT;
			}
		}

		i = TABLE_INDEX(virtual_addr, src_result.bits);

		//printk("setting i=%d on src %x:%d dest %x:%d with flags %x\n", i, src_result.table[i], src_result.bits, dest_result.table[i], dest_result.bits, additional_status);

		// Set the descriptor in the current table, and force the write protect flag on, so we'll
		// get an exception when trying to write to the new page
		dest_result.table[i] = src_result.table[i] | additional_status;
		src_result.table[i] |= additional_status;
		if (!((flags & MMU_FLAG_TYPE) == MMU_TYPE_FIXED) && MMU_TABLE_ADDRESS(src_result.table[i]) != 0) {
			page_ref(MMU_TABLE_ADDRESS(src_result.table[i]), 1U << src_result.bits);
		}
		//printk("%08x: %x (%x) [table: %x, i: %d]\n", virtual_addr, MMU_TABLE_ADDRESS(dest_result.table[i]), MMU_TABLE_STATUS(dest_result.table[i]), dest_result.table, i);

		// Advance to the next address
		if (length < 1U << src_result.bits) {
			panic("attempted to allocate too much memory: length=%d but table is %d\n", length, 1U << src_result.bits);
		}
		length -= 1U << src_result.bits;
		virtual_addr = (((virtual_address_t) virtual_addr) + (1U << src_result.bits));
	}

	return 0;
}

int mmu_table_get_page(mmu_descriptor_t *root_table, virtual_address_t virtual_addr, struct get_page_result *result)
{
	int error;
	uint32_t entry;
	struct get_table_result table_result;

	error = get_table(root_table, virtual_addr, PAGE_SIZE, GET_TABLE_RETURN_ANY_SIZE, &table_result);
	if (error < 0) {
		return error;
	}

	entry = MMU_TABLE_ADDRESS(table_result.table[TABLE_INDEX(virtual_addr, table_result.bits)]);
	if (!entry && virtual_addr > (1U << table_result.bits)) {
		return -ENOENT;
	} else {
		result->size = 1U << table_result.bits;
		result->phys = entry;
	}
	return 0;
}

int mmu_table_set_page(mmu_descriptor_t *root_table, virtual_address_t virtual_addr, physical_address_t physical_addr, size_t page_size, int flags)
{
	int error;
	int status;
	uint32_t i;
	struct get_table_result result;

	error = get_table(root_table, virtual_addr, PAGE_SIZE, GET_TABLE_CREATE_IF_NEEDED | GET_TABLE_RETURN_ANY_SIZE, &result);
	if (error < 0) {
		return error;
	}

	if (1U << result.bits != page_size) {
		log_info("attempted to mmu_table_set_page on the wrong granuale size, expected %d but got %d\n", page_size, result.bits);
		return -EFAULT;
	}

	i = TABLE_INDEX(virtual_addr, result.bits);

	status = MMU_TABLE_STATUS(result.table[i]) | MMU_DT_PAGE_DESCRIPTOR;
	if (flags & MMU_FLAG_WRITE) {
		status &= ~MMU_STATUS_DESC_WP;
	} else {
		status |= MMU_STATUS_DESC_WP;
	}

	result.table[i] = MMU_TABLE_DESCRIPTOR(physical_addr, status);
	return 0;
}

int mmu_table_validate_user_address(mmu_descriptor_t *root_table, virtual_address_t virtual_addr)
{
	uint16_t mmu_sr;
	struct mmu_root_pointer root_pointer;

	MMU_MOVE_FROM_CRP(root_pointer);
	if (root_pointer.table == (physical_address_t) root_table) {
		// TODO should you optionally validate writing?
		asm volatile(
			"ptestr %2, %1@, #7\n"
			"pmove %%psr, %0\n"
			: "=m" (mmu_sr) : "a" (virtual_addr), "i" (0x1)
		);

		return !(mmu_sr & 0xEC00);
	} else {
		int error;
		struct get_table_result result;

		error = get_table(root_table, align_down(virtual_addr, PAGE_SIZE), PAGE_SIZE, GET_TABLE_RETURN_ANY_SIZE, &result);
		return error >= 0;
	}
}

static int mmu_table_print_inner(mmu_descriptor_t *table, uint8_t bits, virtual_address_t virtual_addr)
{
	uint32_t i;

	printk("mmu table for addresses %x to %x [table: %x, bits: %d]\n", virtual_addr, virtual_addr + (1U << bits) - 1, table, bits);
	for (i = 0; i < MMU_TABLE_SIZE; i++) {
		if ((table[i] & MMU_STATUS_DESC_TYPE) == MMU_DT_TABLE) {
			printk("decending at [table: %x, i: %d, bits: %d] into table %x (%x)\n", table, i, bits, MMU_TABLE_ADDRESS(table[i]), MMU_TABLE_STATUS(table[i]));
			mmu_table_print_inner((mmu_descriptor_t *) MMU_TABLE_ADDRESS(table[i]), bits - MMU_TABLE_ADDR_BITS, virtual_addr);
		} else {
			if (table[i]) {
				printk("%08x: %08x to %08x (%x) [table: %x, i: %d, bits: %d]\n", virtual_addr, MMU_TABLE_ADDRESS(table[i]), MMU_TABLE_ADDRESS(table[i]) + (1U << bits) - 1, MMU_TABLE_STATUS(table[i]), table, i, bits);
			}
		}
		virtual_addr += (1U << bits);
	}
	return 0;
}

/// Print the MMU table
///
/// NOTE: this uses the log interface to output the table
int mmu_table_print(mmu_descriptor_t *root_table)
{
	return mmu_table_print_inner(root_table, 32 - MMU_TABLE_INITIAL_SHIFT - MMU_TABLE_ADDR_BITS, 0);
}

