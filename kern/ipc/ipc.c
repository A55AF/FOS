/*
 * ipc.c
 *
 *  Created on: Sep 28, 2026
 *      Author: HP
 */
#include <kern/ipc/ipc.h>
#include <kern/cpu/cpu.h>
#include <kern/mem/kheap.h>
#include <kern/proc/user_environment.h>
#include <inc/error.h>

//==================================================================================//
//============================== GIVEN FUNCTIONS ===================================//
//==================================================================================//
/******************************************************************************/
//TODO: [PROJECT'26.IM#5] IPC#2 - [0] GIVEN FUNCTIONS
//=============================
// [1] Allocate MailboxHandle:
//=============================
//Allocate MailboxHandle object from the local storage of the given env
//Return:
//	a) if found: new MailboxHandle object
//	b) else: NULL
struct MailboxHandle* allocate_mailbox_handle(struct Env* e)
{
	struct MailboxHandle* handle = LIST_FIRST(&(e->__fmbhl__));
	if (handle == NULL) return NULL;
	LIST_REMOVE(&(e->__fmbhl__), handle);
	return handle;
}
//===========================
// [2] Free MailboxHandle:
//===========================
//Free MailboxHandle object by adding it to the local storage of the given env
void free_mailbox_handle(struct Env* e, struct MailboxHandle* mailboxHandle)
{
	if (mailboxHandle == NULL) return ;
	memset(mailboxHandle, 0, sizeof(struct MailboxHandle));
	LIST_INSERT_HEAD(&(e->__fmbhl__), mailboxHandle);
}
/******************************************************************************/

//=====================================================================================//
//============================== REQUIRED FUNCTIONS ===================================//
//=====================================================================================//

/**********************/
/*Kernel IPC Functions*/
/**********************/
int ipc_create_env_mailbox(struct Env *e, uint32 mailboxSize)
{
	//TODO: [PROJECT'26.IM#4] IPC#1 - [2] ipc_create_env_mailbox
	//Your code is here
	//Comment the following line
	warn("Not Implemented Yet!");

	//Note: this function already called in initialize_environment(...)
	return 0;
}
int ipc_delete_env_mailbox(struct Env *e)
{
	//TODO: [PROJECT'26.IM#4] IPC#1 - [3] ipc_delete_env_mailbox
	//Your code is here
	//Comment the following line
	panic("ipc_delete_env_mailbox() is not implemented yet...!!");
}
int ipc_get_mailbox(uint32 mailboxHandle, struct Mailbox **mb, uint8 connectType)
{
	//TODO: [PROJECT'26.IM#5] IPC#2 - [5] ipc_get_mailbox
	//Your code is here
	//Comment the following line
	if(mb == NULL) return E_MB_OPER_FAILED;

	if((mailboxHandle & (1U << 31))) return E_MB_OPER_FAILED;
	mailboxHandle |= (1U << 31);

    if(connectType < MB_OWNER || connectType > MB_RECEIVER) {
        return E_MB_OPER_FAILED;
    }

    struct Env* proc = get_cpu_proc();
    if(proc == NULL) return E_MB_OPER_FAILED;

    acquire_kspinlock(&(proc->mailboxHandles.handleslock));
    struct MailboxHandle* cur;
    struct Mailbox* mailbox = NULL;
    bool found = 0;
    LIST_FOREACH(cur, &(proc->mailboxHandles.mailbox_handles_list), MailboxHandle) {
        if((uint32)cur == mailboxHandle) {
            found = 1;
            mailbox = (struct Mailbox*)cur->mailboxVA;
            break;
        }
    }
    release_kspinlock(&(proc->mailboxHandles.handleslock));
    if(!found)
        return E_MB_NOT_EXIST;

    if(mailbox == NULL) return E_MB_OPER_FAILED;
    acquire_kspinlock(&(mailbox->lk));
    int return_code = 0;
    if(connectType == MB_OWNER) {
        if(mailbox->ownerID != proc->env_id)
            return_code = E_MB_INV_OWNER;
    } else if(connectType == MB_SENDER) {
        if(mailbox->ownerID != proc->env_id) {
            bool found = 0;
            for(int i = 0; i < MB_MAX_SENDERS; i++) {
                uint32 id = mailbox->senders[i];
                if(id == proc->env_id) {
                    found = 1;
                    break;
                }
            }
            if(!found) return_code = E_MB_INV_REQUEST;
        }
    } else if(connectType == MB_RECEIVER) {
        if(mailbox->ownerID != proc->env_id) {
            bool found = 0;
            for(int i = 0; i < MB_MAX_RECEIVERS; i++) {
                uint32 id = mailbox->receivers[i];
                if(id == proc->env_id) {
                    found = 1;
                    break;
                }
            }
            if(!found) return_code = E_MB_INV_REQUEST;
        }
    }
    release_kspinlock(&(mailbox->lk));
    if(!return_code) *mb = mailbox;
    return return_code;
	// panic("ipc_get_mailbox() is not implemented yet...!!");

	/* Get a pointer to the mailbox object using the info from the given handle
	 * "mb" is a return param (passed by reference)
	 */
}

/*************************/
/*Kernel IPC System Calls*/
/*************************/
int sys_ipc_send(uint32 destMailboxHandle, struct Message *msg)
{
	//TODO: [PROJECT'26.IM#4] IPC#1 - [5] sys_ipc_send
	//Your code is here
	//Comment the following line
	panic("sys_ipc_send() is not implemented yet...!!");

}
int sys_ipc_receive(uint32 srcMailboxHandle, struct Message *msg)
{
	//TODO: [PROJECT'26.IM#4] IPC#1 - [7] sys_ipc_receive
	//Your code is here
	//Comment the following line
	panic("sys_ipc_receive() is not implemented yet...!!");

}
int sys_ipc_create_mailbox(char *mailboxName)
{
	//TODO: [PROJECT'26.IM#5] IPC#2 - [1] sys_ipc_create_mailbox
	//Your code is here
	if(mailboxName == NULL )
	    return E_MB_OPER_FAILED;

	if(strlen(mailboxName) >= NAMELEN || strlen(mailboxName) == 0)
	    return E_MB_OPER_FAILED;

	struct Env* proc = get_cpu_proc();
	if(proc == NULL) return E_MB_OPER_FAILED;

	struct Mailbox* cur;
	bool found = 0;
	LIST_FOREACH(cur, &mailbox_list, Mailbox) {
	    if(cur->ownerID == proc->env_id && !strcmp(mailboxName, cur->name)) {
			found = 1;
			break;
		}
	}
	if(found) return E_MB_EXIST;

	if(LIST_SIZE(&mailbox_list) >= MB_MAX_LIST_SIZE)
	    return E_MB_LIST_FULL;

	acquire_kspinlock(&(proc->mailboxHandles.handleslock));
	if(LIST_SIZE(&(proc->mailboxHandles.mailbox_handles_list)) >= MB_MAX_HANDLES) {
	    release_kspinlock(&(proc->mailboxHandles.handleslock));
	    return E_MB_HANDLES_FULL;
	}
	release_kspinlock(&(proc->mailboxHandles.handleslock));

	struct Mailbox* mailbox = kmalloc(sizeof(struct Mailbox));
	memset(mailbox, 0, sizeof(struct Mailbox));
	if(mailbox == NULL) return E_NO_MEM;

	mailbox->ownerID = proc->env_id;
	strcpy(mailbox->name, mailboxName);
	LIST_INIT(&(mailbox->messages));
	mailbox->msgsCnt = 0;
	mailbox->msgsMaxCnt = MB_MAX_MESSAGES;
	init_channel(&(mailbox->blockedSenders), proc->prog_name);
	init_channel(&(mailbox->blockedReceivers), proc->prog_name);
	init_kspinlock(&(mailbox->lk), proc->prog_name);

	acquire_kspinlock(&(proc->mailboxHandles.handleslock));
	struct MailboxHandle* mailbox_handle = allocate_mailbox_handle(proc);
	if(mailbox_handle == NULL) {
	    release_kspinlock(&(proc->mailboxHandles.handleslock));
		kfree(mailbox);
		return E_MB_HANDLES_FULL;
	}
	mailbox_handle->mailboxVA = (uint32)mailbox;
	mailbox_handle->connectionType = MB_OWNER;

	LIST_INSERT_TAIL(&(mailbox_list), mailbox);
	LIST_INSERT_TAIL(&(proc->mailboxHandles.mailbox_handles_list), mailbox_handle);
	release_kspinlock(&(proc->mailboxHandles.handleslock));

	return (int)((uint32)mailbox_handle & ~(1U << 31));
	//Comment the following line
	// panic("sys_ipc_create_mailbox() is not implemented yet...!!");
}

void remove_mailbox_handle(struct Env* proc, struct Mailbox* mb) {
	acquire_kspinlock(&(proc->mailboxHandles.handleslock));
	struct MailboxHandle* cur = NULL;
	LIST_FOREACH(cur, &(proc->mailboxHandles.mailbox_handles_list), MailboxHandle) {
		if(cur->mailboxVA == (uint32)mb) {
			LIST_REMOVE(&(proc->mailboxHandles.mailbox_handles_list), cur);
			free_mailbox_handle(proc, cur);
			break;
		}
	}
	release_kspinlock(&(proc->mailboxHandles.handleslock));
}

void notify_blocked_procs(struct Channel* chan, struct Mailbox* mb, uint8 msg_type) {
	struct Env* proc = NULL;
	LIST_FOREACH(proc, &(chan->queue), Env) {
		struct Mailbox* proc_mb = proc->myMailBox;
		if(proc_mb == NULL) continue;
		struct Message* msg = kmalloc(sizeof(struct Message));
		if(msg == NULL) {
			continue;
		}
		acquire_kspinlock(&(proc_mb->lk));
		if(proc_mb->msgsCnt >= proc_mb->msgsMaxCnt) {
			release_kspinlock(&(proc_mb->lk));
			kfree(msg);
			continue;
		}
		memset(msg, 0, sizeof(struct Message));
		msg->type = msg_type;
		msg->senderID = mb->ownerID;
		msg->receiverID = proc->env_id;
		msg->length = 0;
		LIST_INSERT_TAIL(&(proc_mb->messages), msg);
		proc_mb->msgsCnt++;
		release_kspinlock(&(proc_mb->lk));
	}
}

int sys_ipc_delete_mailbox(uint32 mailboxHandle)
{
	//TODO: [PROJECT'26.IM#5] IPC#2 - [2] sys_ipc_delete_mailbox
	//Your code is here
	struct Mailbox* mb = NULL;
	int get_mb = ipc_get_mailbox(mailboxHandle, &mb, MB_OWNER);
	if(get_mb) return get_mb;

	struct MessagesList tmp_msgs;
	LIST_INIT(&tmp_msgs);

	acquire_kspinlock(&(mb->lk));
	while(!LIST_EMPTY(&(mb->messages))) {
	    struct Message* msg = LIST_FIRST(&(mb->messages));
		LIST_REMOVE(&(mb->messages), msg);
		LIST_INSERT_TAIL(&tmp_msgs, msg);
	}
	mb->msgsCnt = 0;

	for(int i = 0; i < MB_MAX_SENDERS; i++) {
	    uint32 id = mb->senders[i];
		if(!id) continue;
		struct Env* proc = NULL;
		if(envid2env(id, &proc, 0)) continue;
		remove_mailbox_handle(proc, mb);
	}
	for(int i = 0; i < MB_MAX_RECEIVERS; i++) {
	    uint32 id = mb->receivers[i];
		if(!id) continue;
		struct Env* proc = NULL;
		if(envid2env(id, &proc, 0)) continue;
		remove_mailbox_handle(proc, mb);
	}

	struct Env* owner_proc = get_cpu_proc();
	if(owner_proc == NULL) {
    	release_kspinlock(&(mb->lk));
    	return E_MB_OPER_FAILED;
	}

	remove_mailbox_handle(owner_proc, mb);

	LIST_REMOVE(&mailbox_list, mb);
	release_kspinlock(&(mb->lk));

	notify_blocked_procs(&(mb->blockedSenders), mb, MSG_SEND_INV_MB);
	notify_blocked_procs(&(mb->blockedReceivers), mb, MSG_RCV_INV_MB);

	wakeup_all(&(mb->blockedSenders));
	wakeup_all(&(mb->blockedReceivers));


	memset(mb, 0, sizeof(struct Mailbox));
	kfree(mb);

	// move this in the end after releasing the mb
	while(!LIST_EMPTY(&(tmp_msgs))) {
	    struct Message* msg = LIST_FIRST(&(tmp_msgs));
		LIST_REMOVE(&tmp_msgs, msg);
		kfree(msg);
	}

	return 0;
	//Comment the following line
	// panic("sys_ipc_delete_mailbox() is not implemented yet...!!");
}

int sys_ipc_connect(uint32 ownerID, char *mailboxName, uint8 connectType)
{
	//TODO: [PROJECT'26.IM#5] IPC#2 - [3] sys_ipc_connect
	//Your code is here
	if(mailboxName == NULL)
	    return E_MB_OPER_FAILED;

	if(strlen(mailboxName) >= NAMELEN || strlen(mailboxName) == 0)
	    return E_MB_OPER_FAILED;

    if(connectType != MB_SENDER && connectType != MB_RECEIVER) {
        return E_MB_OPER_FAILED;
    }

	struct Env* proc = get_cpu_proc();
	if(proc == NULL) return E_MB_OPER_FAILED;

	struct Mailbox* cur = NULL;
	struct Mailbox* mb = NULL;
	LIST_FOREACH(cur, &(mailbox_list), Mailbox) {
	    if(cur->ownerID == ownerID && !strcmp(cur->name, mailboxName)) {
			mb = cur;
			break;
		}
	}
	if(mb == NULL) return E_MB_NOT_EXIST;

	acquire_kspinlock(&(mb->lk));
	if(mb->ownerID == proc->env_id) {
	    release_kspinlock(&(mb->lk));
	    return E_MB_INV_REQUEST;
	}

	for(int i = 0; i < MB_MAX_SENDERS; i++) {
	    uint32 id = mb->senders[i];
		if(!id) continue;
		if(id == proc->env_id) {
    		release_kspinlock(&(mb->lk));
    		return E_MB_ENV_CONNECTED;
		}
	}

	for(int i = 0; i < MB_MAX_RECEIVERS; i++) {
	    uint32 id = mb->receivers[i];
		if(!id) continue;
		if(id == proc->env_id) {
            release_kspinlock(&(mb->lk));
		    return E_MB_ENV_CONNECTED;
		}
	}

	acquire_kspinlock(&(proc->mailboxHandles.handleslock));
	struct MailboxHandle* mailbox_handle = allocate_mailbox_handle(proc);
	if(mailbox_handle == NULL) {
	    release_kspinlock(&(proc->mailboxHandles.handleslock));
		release_kspinlock(&(mb->lk));
		return E_MB_HANDLES_FULL;
	}
	release_kspinlock(&(proc->mailboxHandles.handleslock));

	if(connectType == MB_SENDER) {
	    bool is_full = 1;
		for(int i = 0; i < MB_MAX_SENDERS; i++) {
		    uint32 *id = &(mb->senders[i]);
			if(!(*id)) {
			    is_full = 0;
				*id = proc->env_id;
				break;
			}
		}
		if(is_full) {
		    acquire_kspinlock(&(proc->mailboxHandles.handleslock));
		    free_mailbox_handle(proc, mailbox_handle);
		    release_kspinlock(&(proc->mailboxHandles.handleslock));
			release_kspinlock(&(mb->lk));
		    return E_MB_OPER_FAILED;
		}
	} else if (connectType == MB_RECEIVER) {
		bool is_full = 1;
		for(int i = 0; i < MB_MAX_RECEIVERS; i++) {
		    uint32 *id = &(mb->receivers[i]);
			if(!(*id)) {
			    is_full = 0;
				*id = proc->env_id;
				break;
			}
		}
		if(is_full) {
            acquire_kspinlock(&(proc->mailboxHandles.handleslock));
            free_mailbox_handle(proc, mailbox_handle);
            release_kspinlock(&(proc->mailboxHandles.handleslock));
            release_kspinlock(&(mb->lk));
		    return E_MB_OPER_FAILED;
		}
	}

	mailbox_handle->mailboxVA = (uint32)mb;
	mailbox_handle->connectionType = connectType;

	acquire_kspinlock(&(proc->mailboxHandles.handleslock));
	LIST_INSERT_TAIL(&(proc->mailboxHandles.mailbox_handles_list), mailbox_handle);
	release_kspinlock(&(proc->mailboxHandles.handleslock));
	release_kspinlock(&(mb->lk));

	return (int)((uint32)mailbox_handle & ~(1U << 31));
	//Comment the following line
	// panic("sys_ipc_connect() is not implemented yet...!!");
}

int sys_ipc_disconnect(uint32 mailboxHandle)
{
	//TODO: [PROJECT'26.IM#5] IPC#2 - [4] sys_ipc_disconnect
	//Your code is here
	if((mailboxHandle & (1U << 31))) return E_MB_NOT_EXIST;
	mailboxHandle |= (1U << 31);

	struct Env* proc = get_cpu_proc();
	if(proc == NULL) return E_MB_OPER_FAILED;

	acquire_kspinlock(&(proc->mailboxHandles.handleslock));
	struct MailboxHandle* cur = NULL;
	struct MailboxHandle* mb_handle = NULL;
	LIST_FOREACH(cur, &(proc->mailboxHandles.mailbox_handles_list), MailboxHandle) {
	    if((uint32)cur == mailboxHandle) {
			mb_handle = cur;
			break;
		}
	}
	if(mb_handle == NULL) {
	    release_kspinlock(&(proc->mailboxHandles.handleslock));
	    return E_MB_NOT_EXIST;
	}

	uint8 connectType = mb_handle->connectionType;
	release_kspinlock(&(proc->mailboxHandles.handleslock));
	if(connectType == MB_OWNER) return E_MB_INV_REQUEST;
	mailboxHandle &= ~(1U << 31);

	struct Mailbox* mb = NULL;
	int return_code = ipc_get_mailbox(mailboxHandle, &mb, connectType);
	if(return_code) return return_code;


	acquire_kspinlock(&(mb->lk));
	acquire_kspinlock(&(proc->mailboxHandles.handleslock));
	if(proc->env_id == mb->ownerID) {
		release_kspinlock(&(proc->mailboxHandles.handleslock));
	    release_kspinlock(&(mb->lk));
		return E_MB_INV_REQUEST;
	}

	if(mb_handle->connectionType == MB_SENDER) {
	    bool found = 0;
	    for(int i = 0; i < MB_MAX_SENDERS; i++) {
			uint32 *id = &(mb->senders[i]);
			if(*id == proc->env_id) {
			    found = 1;
				*id = 0;
				break;
			}
		}
		if(!found) {
			release_kspinlock(&(proc->mailboxHandles.handleslock));
		    release_kspinlock(&(mb->lk));
			return E_MB_INV_REQUEST;
		}
	} else if(mb_handle->connectionType == MB_RECEIVER) {
	    bool found = 0;
		for(int i = 0; i < MB_MAX_RECEIVERS; i++) {
		    uint32 *id = &(mb->receivers[i]);
			if(*id == proc->env_id) {
			    found = 1;
				*id = 0;
				break;
			}
		}
		if(!found) {
			release_kspinlock(&(proc->mailboxHandles.handleslock));
		    release_kspinlock(&(mb->lk));
			return E_MB_INV_REQUEST;
		}
	} else {
		release_kspinlock(&(proc->mailboxHandles.handleslock));
	    release_kspinlock(&(mb->lk));
		return E_MB_INV_REQUEST;
	}

    LIST_REMOVE(&(proc->mailboxHandles.mailbox_handles_list), mb_handle);
	free_mailbox_handle(proc, mb_handle);
	release_kspinlock(&(proc->mailboxHandles.handleslock));
    release_kspinlock(&(mb->lk));

	return 0;
	//Comment the following line
	// panic("sys_ipc_disconnect() is not implemented yet...!!");
}

int sys_ipc_broadcast(uint32 destMailboxHandle, struct Message *msg)
{
	//TODO: [PROJECT'26.IM#5] IPC#2 - [7] sys_ipc_broadcast
	//Your code is here
	int failed = 0;

	if(msg == NULL) return E_MB_INV_MSG;

	if(msg->length > MSG_MAX_SIZE) return E_MB_INV_MSG;

	if(msg->type != MSG_DATA && msg->type != MSG_NULL) return E_MB_INV_MSG;

	struct Env* proc = get_cpu_proc();
	if(proc == NULL) return E_MB_OPER_FAILED;
	
	if (msg->senderID != (uint32)proc->env_id || msg->receiverID != UINT_MAX)
        return E_MB_INV_MSG;

	struct Mailbox* mb = NULL;
	int return_code = ipc_get_mailbox(destMailboxHandle, &mb, MB_SENDER);
	if(return_code) return return_code;

	uint32 receivers[MB_MAX_RECEIVERS];
	acquire_kspinlock(&(mb->lk));
	for(int i = 0; i < MB_MAX_RECEIVERS; i++) {
	    receivers[i] = mb->receivers[i];
	}
	release_kspinlock(&(mb->lk));

	for(int i = 0; i < MB_MAX_RECEIVERS; i++) {
	    uint32 id = receivers[i];
		if(!(id)) continue;

		struct Env* receiver = NULL;
		if(envid2env(id, &receiver, 0)) {
		    failed++;
			continue;
		}

		if(receiver->myMailBox == NULL) {
		    failed++;
			continue;
		}

		struct Message* local_msg = kmalloc(sizeof(struct Message));
		if(local_msg == NULL) {
		    failed++;
			continue;
		}

		memset(local_msg, 0, sizeof(struct Message));
		local_msg->receiverID = msg->receiverID;
		local_msg->length = 0;
		local_msg->senderID = msg->senderID;
		local_msg->type = msg->type;
		if(msg->type == MSG_DATA) {
		    local_msg->length = msg->length;
    		for(int j = 0; j < msg->length; j++) {
    		    local_msg->data[j] = msg->data[j];
    		}
		}

		struct Mailbox* local_mb = receiver->myMailBox;
		acquire_kspinlock(&(local_mb->lk));
		if(local_mb->msgsCnt >= local_mb->msgsMaxCnt) {
		    failed++;
			release_kspinlock(&(local_mb->lk));
			kfree(local_msg);
			continue;
		}

		LIST_INSERT_TAIL(&(receiver->myMailBox->messages), local_msg);
		local_mb->msgsCnt++;
		wakeup_one(&(receiver->myMailBox->blockedReceivers));
		release_kspinlock(&(local_mb->lk));
	}
	return failed;
	//Comment the following line
	// panic("sys_ipc_broadcast() is not implemented yet...!!");
}
