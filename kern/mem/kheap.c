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

int32 kheap_map_new_page(uint32 current_va) {
    struct FrameInfo *ptr_fi = NULL;
    int32 ret = allocate_frame(&ptr_fi);
    if (ret != 0) {
        return ret;
    }
    ret = map_frame(ptr_page_directory, ptr_fi, current_va, PERM_PRESENT | PERM_WRITEABLE);
    if (ret != 0) {
        free_frame(ptr_fi);
        return ret;
    }
    ptr_fi->virtualAddress = current_va;
    return 0;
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

void remove_free_block_boundaries(struct FreeBlock *fb){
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




static int32 kheap_map_range(uint32 start, uint32 number_of_pages) {
	bool mfl_locked = holding_kspinlock(&MemFrameLists.mfllock);
	if(!mfl_locked) acquire_kspinlock(&MemFrameLists.mfllock);

	uint32 *ptr_page_table = NULL;
	for(uint32 page_index = 0; page_index < number_of_pages; ++page_index){
		uint32 current_va = start + (page_index << PGSHIFT);
		if(page_index == 0 || PTX(current_va) == 0){
			get_page_table(ptr_page_directory, current_va, &ptr_page_table);
		}
		struct FrameInfo *ptr_fi = LIST_FIRST(&MemFrameLists.free_frame_list);
		if(ptr_fi == NULL){
			// Roll back already-mapped pages
			for(uint32 j = 0; j < page_index; ++j){
				unmap_frame(ptr_page_directory, start + (j << PGSHIFT));
			}
			if(!mfl_locked) release_kspinlock(&MemFrameLists.mfllock);
			return E_NO_MEM;
		}
		LIST_REMOVE(&MemFrameLists.free_frame_list, ptr_fi);
		ptr_fi->references = 1;
		ptr_fi->virtualAddress = current_va;
		uint32 pa = to_physical_address(ptr_fi);
		uint32 ptx = PTX(current_va);
		uint32 avail = ptr_page_table[ptx] & PERM_AVAILABLE;
		ptr_page_table[ptx] = CONSTRUCT_ENTRY(pa, avail | PERM_PRESENT | PERM_WRITEABLE);
	}

	if(!mfl_locked) release_kspinlock(&MemFrameLists.mfllock);
	return 0;
}

static void kheap_unmap_range(uint32 start, uint32 number_of_pages) {
	bool mfl_locked = holding_kspinlock(&MemFrameLists.mfllock);
	if(!mfl_locked) acquire_kspinlock(&MemFrameLists.mfllock);

	uint32 *ptr_page_table = NULL;
	for(uint32 page_index = 0; page_index < number_of_pages; ++page_index){
		uint32 current_va = start + (page_index << PGSHIFT);
		if(page_index == 0 || PTX(current_va) == 0){
			get_page_table(ptr_page_directory, current_va, &ptr_page_table);
		}
		uint32 ptx = PTX(current_va);
		uint32 pte = ptr_page_table[ptx];
		if(pte & PERM_PRESENT){
			struct FrameInfo *ptr_fi = to_frame_info(EXTRACT_ADDRESS(pte));
			if(--(ptr_fi->references) == 0){
				initialize_frame_info(ptr_fi);
				LIST_INSERT_HEAD(&MemFrameLists.free_frame_list, ptr_fi);
			}
			ptr_page_table[ptx] = pte & PERM_AVAILABLE;
			tlb_invalidate(ptr_page_directory, (void*)current_va);
		}
	}

	if(!mfl_locked) release_kspinlock(&MemFrameLists.mfllock);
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

			// we acquire the lock to not acquire it and release it every page for more speed
//			bool mfl_locked = holding_kspinlock(&MemFrameLists.mfllock);
//			if(!mfl_locked) acquire_kspinlock(&MemFrameLists.mfllock);
//			for(uint32 page_index = 0; page_index < number_of_pages; ++page_index){
//				uint32 current_va = start + page_index * PAGE_SIZE;
//				//int32 alloc_done = alloc_page(ptr_page_directory, current_va, PERM_PRESENT | PERM_WRITEABLE, 0);
//				// ours is faster
//				int32 alloc_done = kheap_map_new_page(current_va);
//				if(alloc_done != 0){
//					for(uint32 j = 0; j < page_index; ++j){
//						unmap_frame(ptr_page_directory, start + j * PAGE_SIZE);
//					}
//					kheapPageAllocBreak = start;
//					if(!islocked) release_kspinlock(&kheap_lock);
//					if(!mfl_locked) release_kspinlock(&MemFrameLists.mfllock);
//					return NULL;
//				}
////				uint32 *pg_table = NULL;
////				struct FrameInfo *frame_info = get_frame_info(ptr_page_directory, current_va, &pg_table);
////				if(frame_info != NULL){
////					frame_info->virtualAddress = current_va;
////				}
//				// we now set the virtual address directly in alloc_page
//			}
//			if(!mfl_locked) release_kspinlock(&MemFrameLists.mfllock);
			if(kheap_map_range(start, number_of_pages) != 0){
				kheapPageAllocBreak = start;
				if(!islocked) release_kspinlock(&kheap_lock);
				return NULL;
			}

			uint32 pg_ind = get_page_ind((void*)start);
			size_starts_from_va[pg_ind] = number_of_pages;
			//release_sleeplock(&KHEAP_SLEEP_LOCK);
	//		cprintf("hsebh\n");
			if(!islocked)release_kspinlock(&kheap_lock);
			return (void*)start;
		}
		else if(free_group->size >= number_of_bytes){
//			uint32 start = free_group->start;
//			for(uint32 page_index = 0; page_index < number_of_pages; ++page_index){
//				uint32 current_va = start + page_index * PAGE_SIZE;
//				int32 alloc_done = alloc_page(ptr_page_directory, current_va, PERM_PRESENT | PERM_WRITEABLE, 0);
//				if(alloc_done != 0){
//					for(uint32 j = 0; j < page_index; ++j){
//						unmap_frame(ptr_page_directory, start + j * PAGE_SIZE);
//					}
//					if(!islocked) release_kspinlock(&kheap_lock);
//					return NULL;
//				}
////				uint32 *pg_table = NULL;
////				struct FrameInfo *frame_info = get_frame_info(ptr_page_directory, current_va, &pg_table);
////				if(frame_info != NULL){
////					frame_info->virtualAddress = current_va;
////				}
//			}

			uint32 start = free_group->start;
			if(kheap_map_range(start, number_of_pages) != 0){
				if(!islocked) release_kspinlock(&kheap_lock);
				return NULL;
			}

			int32 newStart = start + number_of_bytes;
			int32 newSize = free_group->size - number_of_bytes;

			remove_free_block_boundaries(free_group);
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

	// we acquire the lock to not acquire it and release it every page for more speed
//	bool mfl_locked = holding_kspinlock(&MemFrameLists.mfllock);
//	if(!mfl_locked) acquire_kspinlock(&MemFrameLists.mfllock);
//	for(uint32 page_index = 0; page_index < number_of_pages; ++page_index){
//		uint32 current_va = va_int + page_index * PAGE_SIZE;
//
////		uint32 *pg_table = NULL;
////		struct FrameInfo *frame_info = get_frame_info(ptr_page_directory, current_va, &pg_table);
////		if(frame_info != NULL){
////			frame_info->virtualAddress = 0;
////		}
//
//		unmap_frame(ptr_page_directory, current_va);
//	}
//	if(!mfl_locked) release_kspinlock(&MemFrameLists.mfllock);

	kheap_unmap_range(va_int, number_of_pages);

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
		remove_free_block_boundaries(prev);
		LIST_REMOVE(&free_block_kernel_list, prev);
	}
	if(next != NULL){
		cur_size += next->size;
		remove_free_block_boundaries(next);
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
	//TODO: [PROJECT'26.BONUS#1] KERNEL REALLOC - krealloc
	//Your code is here
	//Comment the following line
//	panic("krealloc() is not implemented yet...!!");



	if(virtual_address == NULL) return kmalloc(new_size);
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
	int32 number_of_pages = size_starts_from_va[pg_ind];
	if(number_of_pages == 0 || (number_of_pages != BELONGS_TO_BUDDY && va_int % PAGE_SIZE != 0)){
		if(!islocked) release_kspinlock(&kheap_lock);
		panic("krealloc: this is not start of a block or nothing stored from this va.");
	}

	if(new_size > KERNEL_HEAP_MAX - KERNEL_HEAP_START){
		if(!islocked) release_kspinlock(&kheap_lock);
		return NULL;
	}
	// old is block
	if(number_of_pages == BELONGS_TO_BUDDY){
		// new is block
		if(new_size <= DYN_ALLOC_MAX_BLOCK_SIZE - META_DATA_SIZE){
			void* ret = realloc_block(virtual_address, new_size);
			if(!islocked) release_kspinlock(&kheap_lock);
			return ret;
		}
		// new is page
		void* new_va = kmalloc(new_size);
		if(new_va != NULL){
			memcpy(new_va, virtual_address, get_block_size(virtual_address) - META_DATA_SIZE);
			free_block(virtual_address);
		}
		if(!islocked) release_kspinlock(&kheap_lock);
		return new_va;
	}
	// old is page new is block
	if(new_size <= DYN_ALLOC_MAX_BLOCK_SIZE - META_DATA_SIZE){
		void* new_va = alloc_block(new_size);
		if(new_va == NULL && number_of_pages > 1){
			size_starts_from_va[pg_ind] = 1;
			uint32 rem_start = va_int + PAGE_SIZE;
			size_starts_from_va[get_page_ind((void*)rem_start)] = number_of_pages - 1;
			kfree((void*)rem_start);
			new_va = alloc_block(new_size);
		}
		if(new_va != NULL){
			memcpy(new_va, virtual_address, new_size);
			kfree(virtual_address);
		}
		if(!islocked) release_kspinlock(&kheap_lock);
		return new_va;
	}

	// old is page new is page
	uint32 new_pages = (new_size + PAGE_SIZE - 1) / PAGE_SIZE;
	uint32 new_bytes = new_pages * PAGE_SIZE;
	uint32 old_bytes = number_of_pages * PAGE_SIZE;

	// because why not to check :"
	if(new_pages == number_of_pages){
		if(!islocked) release_kspinlock(&kheap_lock);
		return virtual_address;
	}
	// shrink
	if(new_pages < number_of_pages){
		size_starts_from_va[pg_ind] = new_pages;
		uint32 rem_start = va_int + new_bytes;
		size_starts_from_va[get_page_ind((void*)rem_start)] = number_of_pages - new_pages;
		kfree((void*)rem_start);
		if(!islocked) release_kspinlock(&kheap_lock);
		return virtual_address;
	}

	uint32 extra_pages = new_pages - number_of_pages;
	uint32 extra_bytes = extra_pages * PAGE_SIZE;
	uint32 end_va = va_int + old_bytes;
	// extend => prefer to move the break or use the next space to avoid copying and corrupting the space used
	// also we prefer to use kmalloc directly after so we don't corrupt the data as required
	if(end_va == kheapPageAllocBreak){
		if(extra_bytes <= KERNEL_HEAP_MAX - kheapPageAllocBreak){
			if(kheap_map_range(end_va, extra_pages) == 0){
				kheapPageAllocBreak += extra_bytes;
				size_starts_from_va[pg_ind] = new_pages;
				if(!islocked) release_kspinlock(&kheap_lock);
				return virtual_address;
			}
			if(!islocked) release_kspinlock(&kheap_lock);
			return NULL;
		}
	}

	uint32 end_pg_ind = pg_ind + number_of_pages;
	struct FreeBlock *next = (end_pg_ind < AV_PAGES && free_block_arr[end_pg_ind].size > 0) ? &free_block_arr[end_pg_ind] : NULL;

	if(next != NULL && next->size >= extra_bytes){
		if(kheap_map_range(end_va, extra_pages) != 0){
			if(!islocked) release_kspinlock(&kheap_lock);
			return NULL;
		}
		uint32 newStart = end_va + extra_bytes;
		uint32 newSize = next->size - extra_bytes;
		remove_free_block_boundaries(next);
		LIST_REMOVE(&free_block_kernel_list, next);
		if(newSize > 0){
			struct FreeBlock *rem = &free_block_arr[get_page_ind((void*)newStart)];
			rem->start = newStart;
			rem->size = newSize;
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
