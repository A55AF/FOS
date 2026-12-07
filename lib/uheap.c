#include <inc/lib.h>

#define BELONGS_TO_BUDDY (-10)
#define TOTAL_PAGES ((USER_HEAP_MAX - USER_HEAP_START) / PAGE_SIZE)

struct FreeBlock {
	uint32 start;
	uint32 size;

	LIST_ENTRY(FreeBlock) prev_next_info;
};

LIST_HEAD(FreeBlockList, FreeBlock);
struct FreeBlockList free_block_user_list;

struct FreeBlock free_block_arr[TOTAL_PAGES];
int32 size_starts_from[TOTAL_PAGES];

uint32 get_page_index(void* va){
	return (ROUNDDOWN((uint32)va, PAGE_SIZE) - (int32)USER_HEAP_START) / PAGE_SIZE;
}

struct FreeBlock* get_valid_start(uint32 size) {
	struct FreeBlock *it, *exact_fit = NULL, *worst_fit = NULL;
	// [    FREE    ] | BREAK
	LIST_FOREACH(it, &free_block_user_list, FreeBlock){
		if(it->size == size){
			exact_fit = it;
		}
		if(worst_fit == NULL || worst_fit->size < it->size){
			worst_fit = it;
		}
	}

	if(exact_fit != NULL) {
		return exact_fit;
	}
	if(worst_fit != NULL && worst_fit->size >= size){
		return worst_fit;
	}
	return NULL;
}

/************************************************************************************/
//==================================================================================//
//============================== GIVEN FUNCTIONS ===================================//
//==================================================================================//
//TODO: [PROJECT'26.IM#2] USER HEAP - [0] GIVEN FUNCTION
int __firstTimeFlag = 1;
void uheap_init()
{
	if(__firstTimeFlag)
	{
		buddy_init();
		uheapPlaceStrategy = sys_get_uheap_strategy();
		uheapPageAllocStart = USER_HEAP_START;
		uheapPageAllocBreak = USER_HEAP_START;
		LIST_INIT(&free_block_user_list);
		__firstTimeFlag = 0;
	}
}
/************************************************************************************/

//==================================================================================//
//============================ REQUIRED FUNCTIONS ==================================//
//==================================================================================//

/**************************************************/
/* BLOCK ALLOCATOR */
/**************************************************/
//=================================
// [1] CREATE NEW BUDDY SPACE:
//=================================
void* create_buddy_space()
{
	void* va_start = malloc(PAGE_SIZE);
	if(va_start != NULL) {
		size_starts_from[get_page_index(va_start)] = BELONGS_TO_BUDDY;
	}
	return va_start;
}
//=================================
// [2] DELETE EXISTING BUDDY SPACE:
//=================================
void  delete_buddy_space(void *va)
{
	size_starts_from[get_page_index(va)] = 1;
	free(va);
}

/**************************************************/
/* PAGE ALLOCATOR */
/**************************************************/
//=================================
// [3] ALLOCATE SPACE IN USER HEAP:
//=================================

void* malloc(uint32 size)
{
	//==============================================================
	//DON'T CHANGE THIS CODE========================================
	uheap_init();
	if (size == 0 || size > USER_HEAP_MAX - USER_HEAP_START) return NULL;

	if(size <= DYN_ALLOC_MAX_BLOCK_SIZE - META_DATA_SIZE){
		return alloc_block(size);
	}

	uint32 number_of_pages = (size + PAGE_SIZE - 1) / PAGE_SIZE;
	uint32 number_of_bytes = number_of_pages * PAGE_SIZE;
	struct FreeBlock* free_group = get_valid_start(number_of_bytes);

	if(free_group == NULL){
		uint32 start = uheapPageAllocBreak;
		if(number_of_bytes > USER_HEAP_MAX - (int32)start) {
			return NULL;
		}

		uheapPageAllocBreak += number_of_bytes;

		size_starts_from[get_page_index((void*)start)] = number_of_pages;
		sys_allocate_user_mem(start, number_of_bytes);
		return (void*)start;
	}
	else {
		uint32 start = free_group->start;
		uint32 cur_start = start, cur_size = free_group->size;
		LIST_REMOVE(&free_block_user_list, free_group);

		if(number_of_bytes != cur_size){
			cur_start += number_of_bytes;
			cur_size -= number_of_bytes;

			struct FreeBlock *block_ptr = &free_block_arr[get_page_index((void*)cur_start)];
			block_ptr->start = cur_start;
			block_ptr->size = cur_size;
			LIST_INSERT_HEAD(&free_block_user_list, block_ptr);
		}

		size_starts_from[get_page_index((void*)start)] = number_of_pages;
		sys_allocate_user_mem(start, number_of_bytes);
		return (void*)start;
	}
	return NULL;
}

//=================================
// [4] FREE SPACE FROM USER HEAP:
//=================================
void free(void* virtual_address)
{
	uint32 va_int = (uint32)virtual_address;
	if(virtual_address == NULL || va_int >= uheapPageAllocBreak || va_int < uheapPageAllocStart){
		panic("free (user heap): invalid address");
		return ;
	}


	uint32 pg_ind = get_page_index(virtual_address);
	int32 number_of_pages = size_starts_from[pg_ind];

	if(number_of_pages == 0){
		panic("free (user heap): this is not start of a block or nothing stored from this va.");
		return ;
	}

	if(number_of_pages == BELONGS_TO_BUDDY){
		free_block(virtual_address);
		return ;
	}

	if (va_int % PAGE_SIZE != 0)
		panic("free (user heap): expected the start of a page allocation");

	struct FreeBlock *it = NULL, *prev = NULL, *next = NULL;
	LIST_FOREACH(it, &free_block_user_list, FreeBlock) {
		if (it->start + it->size == va_int) {
			prev = it;
		} else if(va_int + number_of_pages * PAGE_SIZE == it->start){
			next = it;
		}
	}

	uint32 size = number_of_pages * PAGE_SIZE;

	uint32 cur_size = size, cur_start = va_int;

	if(prev != NULL){
		cur_start = prev->start;
		cur_size += prev->size;
		LIST_REMOVE(&free_block_user_list, prev);
	}
	if(next != NULL){
		cur_size += next->size;
		LIST_REMOVE(&free_block_user_list, next);
	}

	if(cur_size + cur_start == uheapPageAllocBreak) {
		uheapPageAllocBreak -= cur_size;
	}
	else {
		struct FreeBlock *block_ptr = &free_block_arr[get_page_index((void*)cur_start)];
		block_ptr->start = cur_start;
		block_ptr->size = cur_size;
		LIST_INSERT_HEAD(&free_block_user_list, block_ptr);
	}

	sys_free_user_mem(va_int, size);

	size_starts_from[pg_ind] = 0;
	return ;
}

// END OF USER HEAP







//=================================
// [5] ALLOCATE SHARED VARIABLE:
//=================================
void* smalloc(char *sharedVarName, uint32 size, uint8 isWritable)
{
	//==============================================================
	//DON'T CHANGE THIS CODE========================================
	uheap_init();
	if (size == 0) return NULL ;
	//==============================================================

	//TODO: [PROJECT'26.IM#6] SHARED MEMORY - [3] smalloc
	//Your code is here
	//Comment the following line
	panic("smalloc() is not implemented yet...!!");
}

//========================================
// [6] SHARE ON ALLOCATED SHARED VARIABLE:
//========================================
void* sget(int32 ownerEnvID, char *sharedVarName)
{
	//==============================================================
	//DON'T CHANGE THIS CODE========================================
	uheap_init();
	//==============================================================

	//TODO: [PROJECT'26.IM#6] SHARED MEMORY - [5] sget
	//Your code is here
	//Comment the following line
	panic("sget() is not implemented yet...!!");
}


//==================================================================================//
//============================== BONUS FUNCTIONS ===================================//
//==================================================================================//
//=================================
// FREE SHARED VARIABLE:
//=================================
void sfree(void* virtual_address)
{
	//TODO: [PROJECT'26.BONUS#4] EXIT #2 - [3] Free Shared Variables (sfree)
	//Your code is here
	//Comment the following line
	panic("sfree() is not implemented yet...!!");
}
