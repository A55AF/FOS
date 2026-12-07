#include "kheap.h"

#include <inc/memlayout.h>
#include <inc/dynamic_allocator.h>
#include <kern/conc/sleeplock.h>
#include <kern/proc/user_environment.h>
#include <kern/mem/memory_manager.h>
#include "../conc/kspinlock.h"
#include "../conc/ksemaphore.h"
#include <kern/cpu/cpu.h>

#define BELONGS_TO_BUDDY (-10)
#define AV_PAGES ((KERNEL_HEAP_MAX - KERNEL_HEAP_START) / PAGE_SIZE)
struct sleeplock KHEAP_SLEEP_LOCK;
struct kspinlock kheap_lock;
struct FreeBlock {
	uint32 start;
	uint32 size;

	LIST_ENTRY(FreeBlock) prev_next_info;
};

LIST_HEAD(FreeBlockList, FreeBlock);
struct FreeBlockList free_block_kernel_list;


int32 size_starts_from_va[AV_PAGES + 1];
struct FreeBlock free_block_arr[AV_PAGES+1];

// we can use same array for l and r
//struct FreeBlock *free_block_arr_end[AV_PAGES + 1];


struct FreeBlock* get_valid_start(uint32 size) {
	struct FreeBlock *it, *exact_fit = NULL, *worst_fit = NULL;

	LIST_FOREACH(it, &free_block_kernel_list, FreeBlock){
		if(it->size == size){
			return it;
		}
		if(worst_fit == NULL || worst_fit->size < it->size){
			worst_fit = it;
		}
	}

	if(worst_fit != NULL && worst_fit->size >= size){
		return worst_fit;
	}
	return NULL;
}

uint32 get_page_index(uint32 address){
	return (address + PAGE_SIZE - 1) / PAGE_SIZE;
}
/************************************************************************************/
//==================================================================================//
//============================== GIVEN FUNCTIONS ===================================//
//==================================================================================//
//TODO: [PROJECT'26.GM#2] KERNEL HEAP - [0] GIVEN FUNCTIONS
//==============================================
// [1] INITIALIZE KERNEL HEAP:
//==============================================
void kheap_init()
{
	//==================================================================================
	//DON'T CHANGE THESE LINES==========================================================
	//==================================================================================
	{
		buddy_init();
		set_kheap_strategy(KHP_PLACE_CUSTOMFIT);
		kheapPageAllocStart = KERNEL_HEAP_START;
		kheapPageAllocBreak = KERNEL_HEAP_START;
	}
	//==================================================================================
	//==================================================================================
	LIST_INIT(&free_block_kernel_list);

    init_kspinlock(&kheap_lock,"kheap lock");
	//init_sleeplock(&KHEAP_SLEEP_LOCK, "kernel heap sleep lock");
}
/************************************************************************************/

//==================================================================================//
//============================ REQUIRED FUNCTIONS ==================================//
//==================================================================================//
/**************************************************/
/* BLOCK ALLOCATOR */
/**************************************************/

int32 get_page_ind(void* va){
	return (ROUNDDOWN((uint32) va, PAGE_SIZE) - KERNEL_HEAP_START) / PAGE_SIZE;
}

void set_free_block_boundaries(struct FreeBlock *fb){
	uint32 start_ind = get_page_ind((void*)fb->start);
	uint32 end_ind = start_ind + (fb->size / PAGE_SIZE) - 1;
	free_block_arr[end_ind].start = fb->start;
}

void clear_free_block_boundaries(struct FreeBlock *fb){
	uint32 start_ind = get_page_ind((void*)fb->start);
	uint32 end_ind = start_ind + (fb->size / PAGE_SIZE) - 1;
	free_block_arr[end_ind].start = 0;
	fb->start = 0;
	fb->size = 0;
}

void* create_buddy_space()
{

	//TODO: [PROJECT'26.GM#2] KERNEL HEAP - [4] create_buddy_space
	//Your code is here
	//Comment the following line
//	panic("create_buddy_space() not implemented");

	bool islocked = holding_kspinlock(&kheap_lock);
	if(!islocked){
		acquire_kspinlock(&kheap_lock);
	}

	void* va = kmalloc(PAGE_SIZE);
	if(va != NULL){
		uint32 page_ind = get_page_ind(va);
		size_starts_from_va[page_ind] = BELONGS_TO_BUDDY;
	}

	if(!islocked){
		release_kspinlock(&kheap_lock);
	}
	return va;
}

void  delete_buddy_space(void *va)
{

	//TODO: [PROJECT'26.GM#2] KERNEL HEAP - [5] delete_buddy_space
	//Your code is here
	//Comment the following line
//	panic("delete_buddy_space() not implemented");

	bool islocked = holding_kspinlock(&kheap_lock);
	if(!islocked){
		acquire_kspinlock(&kheap_lock);
	}

	uint32 pg_ind = get_page_ind(va);
	size_starts_from_va[pg_ind] = 1;
	kfree(va);

	if(!islocked){
		release_kspinlock(&kheap_lock);
	}

}

/**************************************************/
/* PAGE ALLOCATOR */
/**************************************************/
void* kmalloc(unsigned int size)
{
	//TODO: [PROJECT'26.GM#2] KERNEL HEAP - [6] kmalloc
	//Your code is here
	//Comment the following line

	// remaining blocking
	if(size == 0 || size > KERNEL_HEAP_MAX - KERNEL_HEAP_START){
		//cprintf("remaing case\n");
		return NULL;
	}
	bool islocked = holding_kspinlock(&kheap_lock);
	if(!islocked){
		acquire_kspinlock(&kheap_lock);
	}

	if(size <= DYN_ALLOC_MAX_BLOCK_SIZE - META_DATA_SIZE){
	//	cprintf("alloc block ya 7abibi\n");
		void* ret = alloc_block(size);
		if(!islocked)release_kspinlock(&kheap_lock);
		return ret;
		// panic("Dynamic allocator not implemented");
	}
	//acquire_sleeplock(&KHEAP_SLEEP_LOCK);
//    acquire_kspinlock(&kheap_lock);
//    cprintf("ana 5dt el lock\n");
		//	LIST_INSERT_HEAD(&list_to_add, &struct_element);
		int number_of_pages = (size + PAGE_SIZE - 1) / PAGE_SIZE;
		int32 number_of_bytes = number_of_pages * PAGE_SIZE;
		struct FreeBlock* free_group = get_valid_start(number_of_bytes);
		if(free_group == NULL){
			// empty, no free page

			uint32 start = kheapPageAllocBreak;

			if(number_of_pages * PAGE_SIZE > KERNEL_HEAP_MAX - start) {
				if(!islocked)release_kspinlock(&kheap_lock);
				return NULL;
			}

			kheapPageAllocBreak += number_of_pages * PAGE_SIZE;

			for(uint32 page_index = 0; page_index < number_of_pages; ++page_index){
				uint32 current_va = start + page_index * PAGE_SIZE;
				int32 alloc_done = alloc_page(ptr_page_directory, current_va, PERM_PRESENT | PERM_WRITEABLE, 0);
				if(alloc_done != 0){
					for(uint32 j = 0; j < page_index; ++j){
						unmap_frame(ptr_page_directory, start + j * PAGE_SIZE);
					}
					kheapPageAllocBreak = start;
					if(!islocked) release_kspinlock(&kheap_lock);
					return NULL;
				}
//				uint32 *pg_table = NULL;
//				struct FrameInfo *frame_info = get_frame_info(ptr_page_directory, current_va, &pg_table);
//				if(frame_info != NULL){
//					frame_info->virtualAddress = current_va;
//				}
				// we now set the virtual address directly in alloc_page
			}
			uint32 pg_ind = get_page_ind((void*)start);
			size_starts_from_va[pg_ind] = number_of_pages;
			//release_sleeplock(&KHEAP_SLEEP_LOCK);
	//		cprintf("hsebh\n");
			if(!islocked)release_kspinlock(&kheap_lock);
			return (void*)start;
		}
		else if(free_group->size >= number_of_bytes){
			uint32 start = free_group->start;
			for(uint32 page_index = 0; page_index < number_of_pages; ++page_index){
				uint32 current_va = start + page_index * PAGE_SIZE;
				int32 alloc_done = alloc_page(ptr_page_directory, current_va, PERM_PRESENT | PERM_WRITEABLE, 0);
				if(alloc_done != 0){
					for(uint32 j = 0; j < page_index; ++j){
						unmap_frame(ptr_page_directory, start + j * PAGE_SIZE);
					}
					if(!islocked) release_kspinlock(&kheap_lock);
					return NULL;
				}
//				uint32 *pg_table = NULL;
//				struct FrameInfo *frame_info = get_frame_info(ptr_page_directory, current_va, &pg_table);
//				if(frame_info != NULL){
//					frame_info->virtualAddress = current_va;
//				}
			}
			int32 newStart = start + number_of_bytes;
			int32 newSize = free_group->size - number_of_bytes;

			clear_free_block_boundaries(free_group);
			LIST_REMOVE(&free_block_kernel_list, free_group);
			if(newSize > 0){
			    struct FreeBlock *rem = &free_block_arr[get_page_ind((void*)newStart)];
			    rem->start = newStart;
			    rem->size = newSize;
			    LIST_INSERT_HEAD(&free_block_kernel_list, rem);
			    set_free_block_boundaries(rem);
			}

			uint32 pg_ind = get_page_ind((void*)start);
			size_starts_from_va[pg_ind] = number_of_pages;
			//release_sleeplock(&KHEAP_SLEEP_LOCK);
		//	cprintf("hsebh\n");
			if(!islocked)release_kspinlock(&kheap_lock);
			return (void*)start;
		}else{
			release_kspinlock(&kheap_lock);
			panic("fi 7aga 8alt, kernel kmalloc");
		}

	// panic_into_prompt("kmalloc() is not implemented yet...!!");

	/*EFFICIENT IMPLEMENTATION ~O(#FREE BLOCKS + #ALLOCATED PAGES) IS REQUIRED */

}

void kfree(void* virtual_address)
{
	//TODO: [PROJECT'26.GM#2] KERNEL HEAP - [7] kfree
	//Your code is here
	//Comment the following line
//	panic("kfree() not implemented");

	bool islocked = holding_kspinlock(&kheap_lock);
	if(!islocked){
		acquire_kspinlock(&kheap_lock);
	}

	uint32 va_int = (uint32) virtual_address;
	if(virtual_address == NULL || va_int < kheapPageAllocStart || va_int >= kheapPageAllocBreak){
		release_kspinlock(&kheap_lock);
		panic("kfree: invalid address");
	}
	uint32 pg_ind = get_page_ind(virtual_address);
	int32 number_of_pages = size_starts_from_va[pg_ind];
	if(number_of_pages == 0 || (number_of_pages != BELONGS_TO_BUDDY && va_int % PAGE_SIZE != 0)){
		release_kspinlock(&kheap_lock);
		panic("kfree: this is not start of a block or nothing stored from this va.");
		return;
	}
	//acquire_sleeplock(&KHEAP_SLEEP_LOCK);

	if(number_of_pages == BELONGS_TO_BUDDY){

		//release_kspinlock(&kheap_lock);
		free_block(virtual_address);
		//release_sleeplock(&KHEAP_SLEEP_LOCK);
		if(!islocked){
			release_kspinlock(&kheap_lock);
		}
		return;
	}
	// loop from va to end
	// free each block
	// check if merge
	// check if heap break move required
	// update free list if needed
	for(uint32 page_index = 0; page_index < number_of_pages; ++page_index){
		uint32 current_va = va_int + page_index * PAGE_SIZE;

//		uint32 *pg_table = NULL;
//		struct FrameInfo *frame_info = get_frame_info(ptr_page_directory, current_va, &pg_table);
//		if(frame_info != NULL){
//			frame_info->virtualAddress = 0;
//		}

		unmap_frame(ptr_page_directory, current_va);
	}
	size_starts_from_va[pg_ind] = 0;

	// merge with before or after free blocks

//	struct FreeBlock *it = NULL, *prev = NULL, *next = NULL;
//			LIST_FOREACH(it, &free_block_kernel_list, FreeBlock) {
//				if (it->start + it->size == va_int) {
//					prev = it;
//				} else if(va_int + number_of_pages * PAGE_SIZE == it->start){
//					next = it;
//				}
//				if(prev != NULL && next != NULL){
//					break;
//				}
//			}
	struct FreeBlock *prev = (pg_ind > 0 && free_block_arr[pg_ind - 1].start != 0) ? &free_block_arr[get_page_ind((void*)free_block_arr[pg_ind - 1].start)] : NULL;
	uint32 end_pg_ind = pg_ind + number_of_pages;
	struct FreeBlock *next = (end_pg_ind < AV_PAGES && free_block_arr[end_pg_ind].size > 0) ? &free_block_arr[end_pg_ind] : NULL;


	uint32 cur_start = va_int;
	uint32 cur_size = number_of_pages * PAGE_SIZE;
	if(prev != NULL){
		// needs merge with the one before it
		cur_start = prev->start;
		cur_size += prev->size;
		clear_free_block_boundaries(prev);
		LIST_REMOVE(&free_block_kernel_list, prev);
	}
	if(next != NULL){
		cur_size += next->size;
		clear_free_block_boundaries(next);
		LIST_REMOVE(&free_block_kernel_list, next);
	}

	// check if it's the last segment
	if(cur_start + cur_size == kheapPageAllocBreak){
		kheapPageAllocBreak -= cur_size;
		if(!islocked)release_kspinlock(&kheap_lock);
		//		release_sleeplock(&KHEAP_SLEEP_LOCK);
		return;
	}
	struct FreeBlock *cur = &free_block_arr[get_page_ind((void*)cur_start)];
	cur->size = cur_size;
	cur->start = cur_start;
	LIST_INSERT_HEAD(&free_block_kernel_list, cur);
	set_free_block_boundaries(cur);
//	if(prev == NULL){
//		if(next == NULL){
//				struct FreeBlock *cur = &free_block_arr[get_page_ind((void*)cur_start)];
//				cur->size = cur_size;
//				cur->start = cur_start;
//				LIST_INSERT_HEAD(&free_block_kernel_list, cur);
//		}else{
//			next->size += cur_size;
//			next->start = cur_start;
//		}
//	}else {
//		if(next == NULL){
//			prev->size += cur_size;
//		}else{
//			prev->size =+ cur_size + next->size;
//			LIST_REMOVE(&free_block_kernel_list, next);
//		}
//	}
	if(!islocked)release_kspinlock(&kheap_lock);
	//	release_sleeplock(&KHEAP_SLEEP_LOCK);
	return;

	// what about O(#FREED PAGES) only :)
	/*EFFICIENT IMPLEMENTATION ~O(#FREE BLOCKS + #FREED PAGES) IS REQUIRED */

}

unsigned int kheap_physical_address(unsigned int virtual_address)
{
	if(virtual_address < KERNEL_HEAP_START || virtual_address >= KERNEL_HEAP_MAX) return 0;
	uint32 *pg_table = NULL;
	struct FrameInfo *frame_info = get_frame_info(ptr_page_directory, virtual_address, &pg_table);
	if(frame_info == NULL) return 0;
	uint32 offs = virtual_address & 0x00000FFF;
 	return to_physical_address(frame_info) + offs;
}

unsigned int kheap_virtual_address(unsigned int physical_address)
{
	struct FrameInfo *frame_info = to_frame_info(physical_address);
	if(frame_info == NULL) return 0;
	uint32 va_start = frame_info->virtualAddress;
	if(va_start < KERNEL_HEAP_START || va_start >= KERNEL_HEAP_MAX) return 0;
	uint32 offs = physical_address & 0x00000FFF;
	return va_start + offs;
}

//=================================================================================//
//============================== BONUS FUNCTION ===================================//
//=================================================================================//
// krealloc():

//	Attempts to resize the allocated space at "virtual_address" to "new_size" bytes,
//	possibly moving it in the heap.
//	If successful, returns the new virtual_address, in which case the old virtual_address must no longer be accessed.
//	On failure, returns a null pointer, and the old virtual_address remains valid.

//	A call with virtual_address = null is equivalent to kmalloc().
//	A call with new_size = zero is equivalent to kfree().


void *krealloc(void *virtual_address, uint32 new_size)
{
	if(virtual_address == NULL){
		return kmalloc(new_size);
	}
	if(new_size == 0){
		kfree(virtual_address);
		return NULL;
	}

	bool islocked = holding_kspinlock(&kheap_lock);
	if(!islocked){
		acquire_kspinlock(&kheap_lock);
	}

	uint32 va_int = (uint32)virtual_address;
	if(va_int < kheapPageAllocStart || va_int >= kheapPageAllocBreak){
		if(!islocked) release_kspinlock(&kheap_lock);
		panic("krealloc: invalid address");
	}

	uint32 pg_ind = get_page_ind(virtual_address);
	int32 old_info = size_starts_from_va[pg_ind];
	if(old_info == 0 || (old_info != BELONGS_TO_BUDDY && va_int % PAGE_SIZE != 0)){
		if(!islocked) release_kspinlock(&kheap_lock);
		panic("krealloc: invalid address");
	}

	if(old_info == BELONGS_TO_BUDDY){
		if((va_int & (PAGE_SIZE - 1)) < META_DATA_SIZE){
			if(!islocked) release_kspinlock(&kheap_lock);
			panic("krealloc: invalid address");
		}
		uint32 blk_addr = va_int - META_DATA_SIZE;
		struct BlockMetaData* meta = (struct BlockMetaData*)blk_addr;
		if(meta->level < BUDDY_LOWER_LEVEL || meta->level > BUDDY_UPPER_LEVEL || meta->is_free == 1 || (blk_addr & (BLOCK_SIZE(meta->level) - 1)) != 0){
			if(!islocked) release_kspinlock(&kheap_lock);
			panic("krealloc: invalid address");
		}
	}

	if(new_size > KERNEL_HEAP_MAX - KERNEL_HEAP_START){
		if(!islocked) release_kspinlock(&kheap_lock);
		return NULL;
	}

	uint32 max_blk_size = DYN_ALLOC_MAX_BLOCK_SIZE - META_DATA_SIZE;

	if(old_info == BELONGS_TO_BUDDY){
		if(new_size <= max_blk_size){
			void* ret = realloc_block(virtual_address, new_size);
			if(!islocked) release_kspinlock(&kheap_lock);
			return ret;
		}
		uint32 old_payload = get_block_size(virtual_address) - META_DATA_SIZE;
		void* new_va = kmalloc(new_size);
		if(new_va != NULL){
			memcpy(new_va, virtual_address, old_payload);
			free_block(virtual_address);
		}
		if(!islocked) release_kspinlock(&kheap_lock);
		return new_va;
	}

	uint32 old_pages = old_info;
	uint32 old_bytes = old_pages * PAGE_SIZE;

	if(new_size <= max_blk_size){
		void* new_va = alloc_block(new_size);
		if(new_va != NULL){
			memcpy(new_va, virtual_address, new_size);
			kfree(virtual_address);
			if(!islocked) release_kspinlock(&kheap_lock);
			return new_va;
		}
		if(old_pages > 1){
			size_starts_from_va[pg_ind] = 1;
			uint32 rem_va = va_int + PAGE_SIZE;
			size_starts_from_va[get_page_ind((void*)rem_va)] = old_pages - 1;
			kfree((void*)rem_va);
			new_va = alloc_block(new_size);
			if(new_va != NULL){
				memcpy(new_va, virtual_address, new_size);
				kfree(virtual_address);
				if(!islocked) release_kspinlock(&kheap_lock);
				return new_va;
			}
		}
		void* tmp = (void*)(va_int + DYN_ALLOC_MAX_BLOCK_SIZE);
		memmove(tmp, virtual_address, new_size);
		size_starts_from_va[pg_ind] = BELONGS_TO_BUDDY;
		struct BlockMetaData* left = (struct BlockMetaData*)va_int;
		left->level = BUDDY_UPPER_LEVEL;
		left->is_free = 1;
		LIST_INSERT_TAIL(&freeBlockLists[BUDDY_UPPER_LEVEL], left);
		new_va = alloc_block(new_size);
		memcpy(new_va, tmp, new_size);
		struct BlockMetaData* right = (struct BlockMetaData*)(va_int + DYN_ALLOC_MAX_BLOCK_SIZE);
		right->level = BUDDY_UPPER_LEVEL;
		right->is_free = 1;
		LIST_INSERT_TAIL(&freeBlockLists[BUDDY_UPPER_LEVEL], right);
		if(!islocked) release_kspinlock(&kheap_lock);
		return new_va;
	}

	uint32 new_pages = (new_size + PAGE_SIZE - 1) / PAGE_SIZE;
	uint32 new_bytes = new_pages * PAGE_SIZE;

	if(new_pages == old_pages){
		if(!islocked) release_kspinlock(&kheap_lock);
		return virtual_address;
	}

	if(new_pages < old_pages){
		size_starts_from_va[pg_ind] = new_pages;
		uint32 rem_va = va_int + new_bytes;
		size_starts_from_va[get_page_ind((void*)rem_va)] = old_pages - new_pages;
		kfree((void*)rem_va);
		if(!islocked) release_kspinlock(&kheap_lock);
		return virtual_address;
	}

	uint32 needed_pages = new_pages - old_pages;
	uint32 needed_bytes = needed_pages * PAGE_SIZE;
	uint32 end_va = va_int + old_bytes;

	if(end_va == kheapPageAllocBreak && needed_bytes <= KERNEL_HEAP_MAX - kheapPageAllocBreak){
		for(uint32 i = 0; i < needed_pages; ++i){
			int32 alloc_done = alloc_page(ptr_page_directory, end_va + i * PAGE_SIZE, PERM_PRESENT | PERM_WRITEABLE, 0);
			if(alloc_done != 0){
				for(uint32 j = 0; j < i; ++j){
					unmap_frame(ptr_page_directory, end_va + j * PAGE_SIZE);
				}
				if(!islocked) release_kspinlock(&kheap_lock);
				return NULL;
			}
		}
		kheapPageAllocBreak += needed_bytes;
		size_starts_from_va[pg_ind] = new_pages;
		if(!islocked) release_kspinlock(&kheap_lock);
		return virtual_address;
	}

//	struct FreeBlock *it = NULL, *next = NULL;
//	LIST_FOREACH(it, &free_block_kernel_list, FreeBlock){
//		if(it->start == end_va){
//			next = it;
//			break;
//		}
//	}
	uint32 end_pg_ind = get_page_ind((void*)end_va);
	struct FreeBlock *next = (end_va < kheapPageAllocBreak && free_block_arr[end_pg_ind].size > 0) ? &free_block_arr[end_pg_ind] : NULL;

	if(next != NULL && next->size >= needed_bytes){
		for(uint32 i = 0; i < needed_pages; ++i){
			int32 alloc_done = alloc_page(ptr_page_directory, end_va + i * PAGE_SIZE, PERM_PRESENT | PERM_WRITEABLE, 0);
			if(alloc_done != 0){
				for(uint32 j = 0; j < i; ++j){
					unmap_frame(ptr_page_directory, end_va + j * PAGE_SIZE);
				}
				if(!islocked) release_kspinlock(&kheap_lock);
				return NULL;
			}
		}
		uint32 rem_size = next->size - needed_bytes;
		clear_free_block_boundaries(next);
		LIST_REMOVE(&free_block_kernel_list, next);
		if(rem_size > 0){
			uint32 rem_start = end_va + needed_bytes;
			struct FreeBlock *rem = &free_block_arr[get_page_ind((void*)rem_start)];
			rem->start = rem_start;
			rem->size = rem_size;
			LIST_INSERT_HEAD(&free_block_kernel_list, rem);
			set_free_block_boundaries(rem);
		}
		size_starts_from_va[pg_ind] = new_pages;
		if(!islocked) release_kspinlock(&kheap_lock);
		return virtual_address;
	}

	void* new_va = kmalloc(new_size);
	if(new_va != NULL){
		memcpy(new_va, virtual_address, old_bytes);
		kfree(virtual_address);
	}
	if(!islocked) release_kspinlock(&kheap_lock);
	return new_va;
}
