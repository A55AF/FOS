/*
 * fault_handler.c
 *
 *  Created on: Oct 12, 2022
 *      Author: HP
 */

#include "trap.h"
#include <kern/proc/user_environment.h>
#include <kern/cpu/sched.h>
#include <kern/cpu/cpu.h>
#include <kern/disk/pagefile_manager.h>
#include <kern/mem/memory_manager.h>
#include <kern/mem/kheap.h>

//2014 Test Free(): Set it to bypass the PAGE FAULT on an instruction with this length and continue executing the next one
// 0 means don't bypass the PAGE FAULT
uint8 bypassInstrLength = 0;

//===============================
// REPLACEMENT STRATEGIES
//===============================
//2020
void setPageReplacmentAlgorithmLRU(int LRU_TYPE)
{
	assert(LRU_TYPE == PG_REP_LRU_TIME_APPROX || LRU_TYPE == PG_REP_LRU_LISTS_APPROX);
	_PageRepAlgoType = LRU_TYPE ;
}
void setPageReplacmentAlgorithmCLOCK(){_PageRepAlgoType = PG_REP_CLOCK;}
void setPageReplacmentAlgorithmFIFO(){_PageRepAlgoType = PG_REP_FIFO;}
void setPageReplacmentAlgorithmModifiedCLOCK(){_PageRepAlgoType = PG_REP_MODIFIEDCLOCK;}
/*2018*/ void setPageReplacmentAlgorithmDynamicLocal(){_PageRepAlgoType = PG_REP_DYNAMIC_LOCAL;}
/*2021*/ void setPageReplacmentAlgorithmNchanceCLOCK(int PageWSMaxSweeps){_PageRepAlgoType = PG_REP_NchanceCLOCK;  page_WS_max_sweeps = PageWSMaxSweeps;}
/*2024*/ void setFASTNchanceCLOCK(bool fast){ FASTNchanceCLOCK = fast; };
/*2025*/ void setPageReplacmentAlgorithmOPTIMAL(){ _PageRepAlgoType = PG_REP_OPTIMAL; };

//2020
uint32 isPageReplacmentAlgorithmLRU(int LRU_TYPE){return _PageRepAlgoType == LRU_TYPE ? 1 : 0;}
uint32 isPageReplacmentAlgorithmCLOCK(){if(_PageRepAlgoType == PG_REP_CLOCK) return 1; return 0;}
uint32 isPageReplacmentAlgorithmFIFO(){if(_PageRepAlgoType == PG_REP_FIFO) return 1; return 0;}
uint32 isPageReplacmentAlgorithmModifiedCLOCK(){if(_PageRepAlgoType == PG_REP_MODIFIEDCLOCK) return 1; return 0;}
/*2018*/ uint32 isPageReplacmentAlgorithmDynamicLocal(){if(_PageRepAlgoType == PG_REP_DYNAMIC_LOCAL) return 1; return 0;}
/*2021*/ uint32 isPageReplacmentAlgorithmNchanceCLOCK(){if(_PageRepAlgoType == PG_REP_NchanceCLOCK) return 1; return 0;}
/*2021*/ uint32 isPageReplacmentAlgorithmOPTIMAL(){if(_PageRepAlgoType == PG_REP_OPTIMAL) return 1; return 0;}

//===============================
// PAGE BUFFERING
//===============================
void enableModifiedBuffer(uint32 enableIt){_EnableModifiedBuffer = enableIt;}
uint8 isModifiedBufferEnabled(){  return _EnableModifiedBuffer ; }

void enableBuffering(uint32 enableIt){_EnableBuffering = enableIt;}
uint8 isBufferingEnabled(){  return _EnableBuffering ; }

void setModifiedBufferLength(uint32 length) { _ModifiedBufferLength = length;}
uint32 getModifiedBufferLength() { return _ModifiedBufferLength;}

//===============================
// FAULT HANDLERS
//===============================

//==================
// [0] INIT HANDLER:
//==================
void fault_handler_init()
{
	//setPageReplacmentAlgorithmLRU(PG_REP_LRU_LISTS_APPROX);
	setPageReplacmentAlgorithmFIFO();
}
//==================
// [1] MAIN HANDLER:
//==================
/*2022*/
uint32 last_eip = 0;
uint32 before_last_eip = 0;
uint32 last_fault_va = 0;
uint32 before_last_fault_va = 0;
int8 num_repeated_fault  = 0;
extern uint32 sys_calculate_free_frames() ;

struct Env* last_faulted_env = NULL;
void fault_handler(struct Trapframe *tf)
{
	/******************************************************/
	// Read processor's CR2 register to find the faulting address
	uint32 fault_va = rcr2();
	//cprintf("************Faulted VA = %x************\n", fault_va);
	//	print_trapframe(tf);
	/******************************************************/

	//If same fault va for 3 times, then panic
	//UPDATE: 3 FAULTS MUST come from the same environment (or the kernel)
	struct Env* cur_env = get_cpu_proc();

	if (last_fault_va == fault_va && last_faulted_env == cur_env)
	{
		num_repeated_fault++ ;
		if (num_repeated_fault == 3)
		{
			print_trapframe(tf);
			panic("Failed to handle fault! fault @ at va = %x from eip = %x causes va (%x) to be faulted for 3 successive times\n", before_last_fault_va, before_last_eip, fault_va);
		}
	}
	else
	{
		before_last_fault_va = last_fault_va;
		before_last_eip = last_eip;
		num_repeated_fault = 0;
	}
	last_eip = (uint32)tf->tf_eip;
	last_fault_va = fault_va ;
	last_faulted_env = cur_env;
	/******************************************************/

	//2017: Check stack overflow for Kernel
	int userTrap = 0;
	if ((tf->tf_cs & 3) == 3) {
		userTrap = 1;
	}

	if (!userTrap)
	{
		struct CpuInfo* c = mycpu();
		//cprintf("trap from KERNEL\n");
		if (cur_env && fault_va >= (uint32)cur_env->kstack && fault_va < (uint32)cur_env->kstack + PAGE_SIZE)
			panic("User Kernel Stack: overflow exception!");
		else if (fault_va >= (uint32)c->stack && fault_va < (uint32)c->stack + PAGE_SIZE)
			panic("Sched Kernel Stack of CPU #%d: overflow exception!", c - cpus);
#if USE_KHEAP
		if (fault_va >= KERNEL_HEAP_MAX)
			panic("Kernel: heap overflow exception!");
#endif
	}
	//2017: Check stack underflow for User
	else
	{
		//cprintf("trap from USER\n");
		if (fault_va >= USTACKTOP && fault_va < USER_TOP)
			panic("User: stack underflow exception!");
	}

	//get a pointer to the environment that caused the fault at runtime
	struct Env* faulted_env = cur_env;
	if (faulted_env == NULL)
	{
		cprintf("\nFaulted VA = %x\n", fault_va);
		print_trapframe(tf);
		panic("faulted env == NULL!");
	}
	//check the faulted address, is it a table or not ?
	//If the directory entry of the faulted address is NOT PRESENT then
	if ( (faulted_env->env_page_directory[PDX(fault_va)] & PERM_PRESENT) != PERM_PRESENT)
	{
		// we have a table fault =============================================================
		//		cprintf("[%s] user TABLE fault va %08x\n", curenv->prog_name, fault_va);
		//		print_trapframe(tf);

		faulted_env->tableFaultsCounter ++ ;

		//cprintf("table fault @va = %x, from env %s - %d\n", fault_va, faulted_env->prog_name, faulted_env->env_id);
		//print_trapframe(tf);

		table_fault_handler(faulted_env, fault_va);
	}
	else
	{
		if (userTrap)
		{
			/*============================================================================================*/
			//TODO: [PROJECT'26.GM#3] FAULT HANDLER I - [11] Check for invalid pointers
			//(e.g. pointing to unmarked user heap page, kernel or wrong access rights),
			//your code is here
#define aand &&
#define andwise &
			uint32* table = NULL;
			get_page_table(faulted_env->env_page_directory, fault_va, &table);
			int perms;
			if (table == NULL){
				panic("Page table does not exist\n") ;
			}
			else{
				perms = table[PTX(fault_va)] ;
			}
			if(fault_va>= USER_LIMIT)
			{
				cprintf("Page is in the kernel space sorry") ;
				env_exit() ;
			}
			if(!(perms andwise PERM_UHPAGE) aand (fault_va >= USER_HEAP_START aand fault_va < USER_HEAP_MAX))
			{
				cprintf("Page is not marked as a user heap page sorry") ;
				env_exit() ;
			}

			// TO BE REVIEWD - ebrahim edited this
			// the old condition misses the read only pages and present pages that doesn't have perm user
//			if(!(perms andwise PERM_WRITEABLE) aand (perms andwise PERM_PRESENT)){

			uint32 pde = faulted_env->env_page_directory[PDX(fault_va)];
			if ((perms & PERM_PRESENT) &&
			    (!(perms & PERM_WRITEABLE) || !(perms & PERM_USER) ||
			     !(pde & PERM_WRITEABLE)   || !(pde & PERM_USER)))
			{
				cprintf("Page is not writable sorry") ;
				env_exit() ;
			}

			/*============================================================================================*/
		}

		/*2022: Check if fault due to Access Rights */
		int perms = pt_get_page_permissions(faulted_env->env_page_directory, fault_va);
		if (perms & PERM_PRESENT)
			panic("Page @va=%x is exist! page fault due to violation of ACCESS RIGHTS\n", fault_va) ;
		/*============================================================================================*/

		// we have normal page fault =============================================================
		faulted_env->pageFaultsCounter ++ ;

//		cprintf("[%08s] user PAGE fault va %08x\n", faulted_env->prog_name, fault_va);
//		cprintf("\nPage working set BEFORE fault handler...\n");
//		env_page_ws_print(faulted_env);
		//int ffb = sys_calculate_free_frames();

		if(isBufferingEnabled())
		{
			__page_fault_handler_with_buffering(faulted_env, fault_va);
		}
		else
		{
			page_fault_handler(faulted_env, fault_va);
		}

		//2026: IF SUCCESSFULLY HANDLE THE FAULT, RESET THE REPETITION VALUE (Bug is handled el7 :))
		//To avoid considering 3 successive SUCCESSFUL faults on same page as an error
		{
			num_repeated_fault = 0;
			last_eip = 0;
			before_last_eip = 0;
			last_fault_va = 0;
			before_last_fault_va = 0;
		}
//		cprintf("\nPage working set AFTER fault handler...\n");
//		env_page_ws_print(faulted_env);
		//		int ffa = sys_calculate_free_frames();
		//		cprintf("fault handling @%x: difference in free frames (after - before = %d)\n", fault_va, ffa - ffb);
	}

	/*************************************************************/
	//Refresh the TLB cache
	tlbflush();
	/*************************************************************/
}


//=========================
// [2] TABLE FAULT HANDLER:
//=========================
void table_fault_handler(struct Env * curenv, uint32 fault_va)
{
	//cprintf("table_fault_handler @%x\n", fault_va);
	//panic("table_fault_handler() is not implemented yet...!!");
	//Check if it's a stack page
	uint32* ptr_table;
#if USE_KHEAP
	{
		ptr_table = create_page_table(curenv->env_page_directory, (uint32)fault_va);
	}
#else
	{
		__static_cpt(curenv->env_page_directory, (uint32)fault_va, &ptr_table);
	}
#endif
}

//=========================
// [3] PAGE FAULT HANDLER:
//=========================
/* Calculate the number of page faults according th the OPTIMAL replacement strategy
 * Given:
 * 	1. Initial Working Set List (that the process started with)
 * 	2. Max Working Set Size
 * 	3. Page References List (contains the stream of referenced VAs till the process finished)
 *
 * 	IMPORTANT: This function SHOULD NOT change any of the given lists
 */
int get_optimal_num_faults(struct WS_List *initWorkingSet, int maxWSSize, struct PageRef_List *pageReferences)
{
	panic("get_optimal_num_faults() is not implemented yet...!!");
}

void page_fault_handler(struct Env * faulted_env, uint32 fault_va)
{
#if USE_KHEAP
	struct WorkingSetElement *victimWSElement = NULL;
	uint32 activeWSSize = LIST_SIZE(&(faulted_env->page_WS_active_list));
	uint32 secondWSSize = LIST_SIZE(&(faulted_env->page_WS_second_list));
#else
	int iWS =faulted_env->page_last_WS_index;
	uint32 activeWSSize = env_page_ws_get_size(faulted_env);
#endif
	if(activeWSSize + secondWSSize < (faulted_env->page_WS_max_size))
	{
		if(isPageReplacmentAlgorithmFIFO())
		{
#define aand &&
#define oor ||
			//TODO: [PROJECT'26.GM#3] FAULT HANDLER I - [12] Placement
			//Your code is here
			//Comment the following line
			// panic("page_fault_handler().FIFO PLACEMENT is not implemented yet...!!");

			int frame_suc = alloc_page(faulted_env->env_page_directory, fault_va, PERM_USER|PERM_WRITEABLE|PERM_PRESENT, 0);
			if(frame_suc == E_NO_MEM)
			{
				panic("No free frames to allocate for the faulted page sorry\n") ;
			}
		//	struct FrameInfo *ptr_frame_info;
		//	allocate_frame(&ptr_frame_info);
		//	map_frame(faulted_env->env_page_directory, ptr_frame_info, fault_va,PERM_PRESENT | PERM_USER | PERM_WRITEABLE);
			int tmp = pf_read_env_page(faulted_env, (void *)fault_va);
			if(tmp == E_PAGE_NOT_EXIST_IN_PF)
			{
				// if page not a stack or a heap page, exit the env

				if (!((fault_va >= USER_HEAP_START aand fault_va < USER_HEAP_MAX)
						oor (fault_va >= USTACKBOTTOM aand fault_va < USTACKTOP)))
				{
				    cprintf("Page is not a stack or a heap page sorry");

				    unmap_frame(faulted_env->env_page_directory, fault_va);
				    env_exit();
				}
			}
			struct WorkingSetElement* wsee = env_page_ws_list_create_element(faulted_env, fault_va);
			if(faulted_env->page_last_WS_element == NULL){

     			LIST_INSERT_TAIL(&(faulted_env->page_WS_active_list), wsee);
     			if (LIST_SIZE(&(faulted_env->page_WS_active_list))
     					== faulted_env->page_WS_max_size) {
     				faulted_env->page_last_WS_element = LIST_FIRST(
     						&(faulted_env->page_WS_active_list));
     			}

             }else{
            	 LIST_INSERT_BEFORE(&(faulted_env->page_WS_active_list),faulted_env->page_last_WS_element,wsee);
             }
			// do we need to mark the present bit of the page as 1? I think it should be done in the alloc_page function
		//	LIST_INSERT_TAIL(&(faulted_env->page_WS_active_list), wsee);
			// make last element points to tail if tests failed
		}
		else if(isPageReplacmentAlgorithmLRU(PG_REP_LRU_LISTS_APPROX))
		{
			//TODO: [PROJECT'26.IM#1] FAULT HANDLER II - [2] LRU Placement
			//Your code is here
			//Comment the following line
			//panic("page_fault_handler().LRU PLACEMENT is not implemented yet...!!");

			// how to know that the faulted page is in the second list?
			// we loop through the second list and check if the faulted page is in it?
			// we should reconsider the 3 free bits to use it?
		//	cprintf("heloooooooooooo\n") ;

			uint32 activeCapp = faulted_env->page_WS_max_size - faulted_env->page_2nd_WS_size;
   			struct WorkingSetElement* wsee = NULL;
    		struct WorkingSetElement* elm;
    		LIST_FOREACH(elm, &(faulted_env->page_WS_second_list), WorkingSetElement)
   			{
       			if (ROUNDDOWN(elm->virtual_address, PAGE_SIZE) == ROUNDDOWN(fault_va, PAGE_SIZE))
        		{
            		wsee = elm;
            		break;
        		}
    		}
    		bool found = (wsee != NULL);
    		if (!found)
    		{
				// if the faulted page is not in the second list, we need to add it to the active list
        		int frame_suc = alloc_page(faulted_env->env_page_directory, fault_va, PERM_USER|PERM_WRITEABLE|PERM_PRESENT, 0);
        		if (frame_suc == E_NO_MEM)
           	 		panic("No free frames\n");
        		int tmp = pf_read_env_page(faulted_env, (void*)fault_va);
        		if (tmp == E_PAGE_NOT_EXIST_IN_PF)
        		{
            		if (!((fault_va >= USER_HEAP_START && fault_va < USER_HEAP_MAX) ||
                  		(fault_va >= USTACKBOTTOM && fault_va < USTACKTOP)))
            		{
                		unmap_frame(faulted_env->env_page_directory, fault_va);
                		env_exit();
            		}
        		}
        		wsee = env_page_ws_list_create_element(faulted_env, fault_va);
    		}
    		if (LIST_SIZE(&(faulted_env->page_WS_active_list)) >= activeCapp)
    		{
				// if the active list if full, we need to remove the last element from the active list and add it to the second list
				// i saw that there's activeWSSize above, dunno if we r allowed to use it nor why didn't he mention it?
        		struct WorkingSetElement* demoteed = LIST_LAST(&(faulted_env->page_WS_active_list));
        		pt_set_page_permissions(faulted_env->env_page_directory, demoteed->virtual_address, 0, PERM_PRESENT);
        		LIST_REMOVE(&(faulted_env->page_WS_active_list), demoteed);
        		LIST_INSERT_HEAD(&(faulted_env->page_WS_second_list), demoteed);
    		}

    		if (found)
    		{
        		LIST_REMOVE(&(faulted_env->page_WS_second_list), wsee);
        		pt_set_page_permissions(faulted_env->env_page_directory, wsee->virtual_address, PERM_PRESENT, 0);
    		}
    		LIST_INSERT_HEAD(&(faulted_env->page_WS_active_list), wsee);
    		faulted_env->page_last_WS_element = LIST_LAST(&(faulted_env->page_WS_active_list));

		}
	}
	else
	{
		if (isPageReplacmentAlgorithmFIFO())
		{
			//TODO: [PROJECT'26.IM#1] FAULT HANDLER II - [1] FIFO Replacement
			//Your code is here
			//Comment the following line
			//panic("page_fault_handler().FIFO REPLACEMENT is not implemented yet...!!");
			victimWSElement = faulted_env->page_last_WS_element;
    		uint32 victim_va = victimWSElement->virtual_address;
    		uint32 perms = pt_get_page_permissions(faulted_env->env_page_directory, victim_va);
    		if (perms & PERM_MODIFIED)
    		{
        		uint32* ptr_table = NULL;
        		struct FrameInfo* fi = get_frame_info(faulted_env->env_page_directory, victim_va, &ptr_table);
        		pf_update_env_page(faulted_env, victim_va, fi);
    		}
    		unmap_frame(faulted_env->env_page_directory, victim_va);
    		int frame_suc = alloc_page(faulted_env->env_page_directory, fault_va, PERM_USER|PERM_WRITEABLE|PERM_PRESENT, 0);
    		if (frame_suc == E_NO_MEM)
        		panic("No free frames\n");

    		if (pf_read_env_page(faulted_env, (void*)fault_va) == E_PAGE_NOT_EXIST_IN_PF)
    		{
        		if (!((fault_va >= USER_HEAP_START && fault_va < USER_HEAP_MAX) || (fault_va >= USTACKBOTTOM && fault_va < USTACKTOP)))
        		{
            		cprintf("Page is not a stack or a heap page sorry");
            		unmap_frame(faulted_env->env_page_directory, fault_va);
            		env_exit();
        		}
    		}
    		victimWSElement->virtual_address = ROUNDDOWN(fault_va, PAGE_SIZE);
    		struct WorkingSetElement* next = LIST_NEXT(victimWSElement);
    		if (next == NULL)
        		next = LIST_FIRST(&(faulted_env->page_WS_active_list));
    		faulted_env->page_last_WS_element = next;


		}
		else if (isPageReplacmentAlgorithmLRU(PG_REP_LRU_LISTS_APPROX))
		{
			//TODO: [PROJECT'26.IM#1] FAULT HANDLER II - [3] LRU Replacement
			//Your code is here
			//Comment the following line
		//	panic("page_fault_handler().LRU REPLACEMENT is not implemented yet...!!");
    		struct WorkingSetElement* wsee = NULL;
    		struct WorkingSetElement* elm;
    		LIST_FOREACH(elm, &(faulted_env->page_WS_second_list), WorkingSetElement)
    		{
        		if (ROUNDDOWN(elm->virtual_address, PAGE_SIZE) == ROUNDDOWN(fault_va, PAGE_SIZE))
        		{
            		wsee = elm;
            		break;
        		}
    		}
    		struct WorkingSetElement* activeVictim = LIST_LAST(&(faulted_env->page_WS_active_list));
    		if (wsee != NULL)
    		{
				// swap if the faulted page is in the second list
        		pt_set_page_permissions(faulted_env->env_page_directory, activeVictim->virtual_address, 0, PERM_PRESENT);
        		LIST_REMOVE(&(faulted_env->page_WS_active_list), activeVictim);
        		LIST_INSERT_HEAD(&(faulted_env->page_WS_second_list), activeVictim);

        		LIST_REMOVE(&(faulted_env->page_WS_second_list), wsee);
        		pt_set_page_permissions(faulted_env->env_page_directory, wsee->virtual_address, PERM_PRESENT, 0);
        		LIST_INSERT_HEAD(&(faulted_env->page_WS_active_list), wsee);
    		}
    		else
    		{
        		struct WorkingSetElement* victim = LIST_LAST(&(faulted_env->page_WS_second_list));
        		uint32* ptr_table = NULL;
        		uint32 perms = pt_get_page_permissions(faulted_env->env_page_directory, victim->virtual_address);
        		if (perms & PERM_MODIFIED)
        		{
            		struct FrameInfo* fi = get_frame_info(faulted_env->env_page_directory, victim->virtual_address, &ptr_table);
            		pf_update_env_page(faulted_env, victim->virtual_address, fi);
        		}
        		LIST_REMOVE(&(faulted_env->page_WS_second_list), victim);
        		unmap_frame(faulted_env->env_page_directory, victim->virtual_address);
        		kfree(victim);
        		int frame_suc = alloc_page(faulted_env->env_page_directory, fault_va, PERM_USER|PERM_WRITEABLE|PERM_PRESENT, 0);
        		if (frame_suc == E_NO_MEM){
					panic("No free frames\n");
				}
			//	allocate_frame(&ptr_frame);
			//	map_frame(faulted_env->env_page_directory, ptr_frame, fault_va, PERM_PRESENT | PERM_USER | PERM_WRITEABLE);
        		int tmp = pf_read_env_page(faulted_env, (void*)fault_va);
        		if (tmp == E_PAGE_NOT_EXIST_IN_PF)
        		{
            		if (!((fault_va >= USER_HEAP_START && fault_va < USER_HEAP_MAX) || (fault_va >= USTACKBOTTOM && fault_va < USTACKTOP)))
            		{
                		unmap_frame(faulted_env->env_page_directory, fault_va);
                		env_exit();
            		}
        		}
        		wsee = env_page_ws_list_create_element(faulted_env, fault_va);
        		pt_set_page_permissions(faulted_env->env_page_directory, activeVictim->virtual_address, 0, PERM_PRESENT);
        		LIST_REMOVE(&(faulted_env->page_WS_active_list), activeVictim);
        		LIST_INSERT_HEAD(&(faulted_env->page_WS_second_list), activeVictim);
        		LIST_INSERT_HEAD(&(faulted_env->page_WS_active_list), wsee);
    		}
    		faulted_env->page_last_WS_element = LIST_LAST(&(faulted_env->page_WS_active_list));
		}
	}

}

void __page_fault_handler_with_buffering(struct Env * curenv, uint32 fault_va)
{
	panic("this function is not required...!!");
}
