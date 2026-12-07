/*
 * ipc.c
 *
 *  Created on: Sep 28, 2026
 *      Author: HP
 */
#include <kern/ipc/ipc.h>

#include <inc/string.h>
#include <inc/error.h>
#include <inc/assert.h>
#include <kern/mem/kheap.h>
#include <kern/proc/user_environment.h>
#include <kern/cpu/cpu.h>
#include <kern/cpu/sched.h>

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
struct kspinlock mailbox_list_lock = {
    .locked = 0,
    .name = "mailbox_list_lock",
    .cpu = NULL
};


void copy_message(struct Message * src, struct Message * dest){
	dest->type = src->type;
	dest->receiverID = src->receiverID;
	dest->senderID = src->senderID;
	dest->length = 0;
	if(dest->type == MSG_DATA){
		dest->length = src->length;
		for(int i=0; i<dest->length; i++){
			dest->data[i] = src->data[i];
		}
	}else {
		memset(dest->data, 0, sizeof(dest->data));
	}
}

int ipc_create_env_mailbox(struct Env *e, uint32 mailboxSize)
{
	//TODO: [PROJECT'26.IM#4] IPC#1 - [2] ipc_create_env_mailbox
	//Your code is here
	//Comment the following line
	// warn("Not Implemented Yet!");

	//Note: this function already called in initialize_environment(...)

	if(e == NULL){
		return E_BAD_ENV;
	}

	void* space = kmalloc(sizeof(struct Mailbox));
	if(space == NULL){
		return E_NO_MEM;
	}

	struct Mailbox * mailbox = (struct Mailbox *)space;

	memset(mailbox, 0, sizeof(struct Mailbox)); // this is mainly for recievers and senders array


	mailbox->ownerID = e->env_id;
	LIST_INIT(&(mailbox->messages));
	mailbox->msgsCnt = 0;
	mailbox->msgsMaxCnt = mailboxSize;
	init_channel(&(mailbox->blockedReceivers), "blocked recievers");
	init_channel(&(mailbox->blockedSenders), "blocked senders");
	init_kspinlock(&(mailbox->lk), "lock");
	for(int i=0; i<NAMELEN; i++){
		mailbox->name[i] = e->prog_name[i];
	}
	e->myMailBox = mailbox;

	return 0;
}
int ipc_delete_env_mailbox(struct Env *e)
{
	//TODO: [PROJECT'26.IM#4] IPC#1 - [3] ipc_delete_env_mailbox
	//Your code is here
	//Comment the following line
	// panic("ipc_delete_env_mailbox() is not implemented yet...!!");
	if(e == NULL || e->myMailBox == NULL){
		return E_MB_NOT_EXIST;
	}
	struct Mailbox *mb = e->myMailBox;
	struct MessagesList msgs;
	LIST_INIT(&msgs);

	acquire_kspinlock(&(mb->lk));
	e->myMailBox = NULL;


	while(!LIST_EMPTY(&(mb->messages))){
		struct Message *cur = LIST_FIRST(&(mb->messages));
		LIST_REMOVE(&(mb->messages), cur);
		LIST_INSERT_TAIL(&msgs, cur);
	}
	mb->msgsCnt = 0;
	mb->msgsMaxCnt=0;
	mb->ownerID=0;
	memset(mb->name, 0, NAMELEN);
	memset(mb->senders, 0, sizeof(mb->senders));
	memset(mb->receivers, 0, sizeof(mb->receivers));

	release_kspinlock(&(mb->lk));

	while (!LIST_EMPTY(&msgs)){
		struct Message *cur = LIST_FIRST(&msgs);
		LIST_REMOVE(&msgs, cur);
		kfree(cur);
	}


	bool qlock_held = holding_kspinlock(&ProcessQueues.qlock);
	if(!qlock_held) acquire_kspinlock(&ProcessQueues.qlock);
	int blocked_cnt = queue_size(&(mb->blockedSenders.queue));
	if(!qlock_held) release_kspinlock(&ProcessQueues.qlock);

	if(blocked_cnt){
		struct Env **blocked_senders = (struct Env **)kmalloc(blocked_cnt * sizeof(struct Env *));
		if(blocked_senders != NULL){
			if(!qlock_held) acquire_kspinlock(&ProcessQueues.qlock);
			int j=0;
			struct Env *s = NULL;
			LIST_FOREACH(s, &(mb->blockedSenders.queue), Env){
				if(j<blocked_cnt)
					blocked_senders[j++] = s;
			}
			if(!qlock_held) release_kspinlock(&ProcessQueues.qlock);
			for(int i=0; i<j; i++){
				struct Env * s = blocked_senders[i];
				if(s == NULL)continue;
				struct Mailbox * smb = s->myMailBox;
				if(smb == NULL)continue;
				struct Message *msg = (struct Message *)kmalloc(sizeof(struct Message));
				if(msg == NULL)continue;
				memset(msg, 0, sizeof(struct Message));
				msg->senderID = e->env_id;
				msg->receiverID = s->env_id;
				msg->type = MSG_SEND_INV_MB;
				msg->length = 0;

				bool sent = 0;

				acquire_kspinlock(&(smb->lk));
				if (smb == s->myMailBox &&
					smb->msgsMaxCnt > 0 &&
					smb->msgsCnt < smb->msgsMaxCnt)
				{
					LIST_INSERT_TAIL(&(smb->messages), msg);
					smb->msgsCnt++;
					wakeup_one(&(smb->blockedReceivers));
					sent = 1;
				}
				release_kspinlock(&(smb->lk));

				if(!sent)kfree(msg);

			}
			kfree(blocked_senders);
		}
	}

	wakeup_all(&(mb->blockedSenders));
	wakeup_all(&(mb->blockedReceivers));

	kfree(mb);

	return 0;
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
    uint8 connectionType = 0;
    LIST_FOREACH(cur, &(proc->mailboxHandles.mailbox_handles_list), MailboxHandle) {
        if((uint32)cur == mailboxHandle) {
            mailbox = (struct Mailbox*)cur->mailboxVA;
            connectionType = cur->connectionType;
            break;
        }
    }
    release_kspinlock(&(proc->mailboxHandles.handleslock));
    if(mailbox == NULL)
        return E_MB_NOT_EXIST;

    if(connectType == MB_OWNER && connectionType != MB_OWNER)
    	return E_MB_INV_OWNER;
    if(connectionType != MB_OWNER && connectionType != connectType)
    	return E_MB_INV_REQUEST;

    acquire_kspinlock(&(mailbox->lk));
    int return_code = 0;
    if(mailbox->ownerID != proc->env_id) {
    	if(connectType == MB_OWNER) {
    		return_code = E_MB_INV_OWNER;
    	} else if (connectType == MB_SENDER) {
    		bool found = 0;
    		for(int i = 0; i < MB_MAX_SENDERS; i++) {
    			if(mailbox->senders[i] == proc->env_id) {
    				found = 1;
    				break;
    			}
    		}
    		if(!found) return_code = E_MB_INV_REQUEST;
    	} else {
    		bool found = 0;
    		for(int i = 0; i < MB_MAX_RECEIVERS; i++) {
    			if(mailbox->receivers[i] == proc->env_id) {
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
	// panic("sys_ipc_send() is not implemented yet...!!");

	struct Mailbox * dest_mb = NULL;
	if(destMailboxHandle == 0){
		// private mailbox

		struct Env * dest_env = NULL;
		int ret = envid2env(msg->receiverID, &dest_env, 0);
		if(ret != 0 || dest_env == NULL)return E_MB_NOT_EXIST;
		dest_mb = dest_env->myMailBox;
	}else{
		// ipc2
		int ret = ipc_get_mailbox(destMailboxHandle, &dest_mb, MB_SENDER);

		// i'm assuming that E_MB_INV_REQUEST check happens in ipc2
		if (ret != 0)
			return ret;
	}

	if(dest_mb == NULL)return E_MB_NOT_EXIST;


	struct Message *nmsg = (struct Message *)kmalloc(sizeof(struct Message));

	// this was not mentioned in slides but i think it's necessary
	if(nmsg == NULL){
		return E_NO_MEM;
	}
//	memset(nmsg, 0, sizeof(struct Message));
//
//	nmsg->length = msg->length;
//	nmsg->receiverID = msg->receiverID;
//	nmsg->senderID = msg->senderID;
//	nmsg->type = msg->type;
//
//	if(nmsg->type == MSG_DATA)
//		for(int i=0; i<MSG_MAX_SIZE; i++){
//			nmsg->data[i] = msg->data[i];
//		}

	copy_message(msg, nmsg);

	acquire_kspinlock(&(dest_mb->lk));

	while(dest_mb->msgsMaxCnt>0 && dest_mb->msgsCnt == dest_mb->msgsMaxCnt){
		// block on senders channel
		sleep(&(dest_mb->blockedSenders), &(dest_mb->lk));
	}

	if (dest_mb->msgsMaxCnt == 0)
		{
			release_kspinlock(&(dest_mb->lk));
			kfree(nmsg);
			return E_MB_NOT_EXIST;
		}

	LIST_INSERT_TAIL(&(dest_mb->messages), nmsg);
	dest_mb->msgsCnt++;
	if(!LIST_EMPTY(&(dest_mb->blockedReceivers.queue)))
		wakeup_one (&(dest_mb->blockedReceivers));

	release_kspinlock(&(dest_mb->lk));

	return 0;

}
int sys_ipc_receive(uint32 srcMailboxHandle, struct Message *msg)
{
	//TODO: [PROJECT'26.IM#4] IPC#1 - [7] sys_ipc_receive
	//Your code is here
	//Comment the following line
	// panic("sys_ipc_receive() is not implemented yet...!!");

	struct Mailbox * src_mb = NULL;
	if(srcMailboxHandle == 0){
		// private mailbox (cur env)

		struct Env *curEnv = get_cpu_proc();

		if(curEnv == NULL || curEnv->myMailBox == NULL){
			return E_MB_NOT_EXIST;
		}
		src_mb = curEnv->myMailBox;

	}else{
		// ipc2
		int ret = ipc_get_mailbox(srcMailboxHandle, &src_mb, MB_RECEIVER);
		if (ret != 0)
			return ret;
	}
	if(src_mb == NULL){
		return E_MB_NOT_EXIST;
	}

	struct Message * kernel_msg = NULL;

	acquire_kspinlock(&(src_mb->lk));

	while(src_mb->msgsMaxCnt > 0 && src_mb->msgsCnt == 0){
		sleep(&(src_mb->blockedReceivers), &(src_mb->lk));
	}
	// mb deleted while sleeping
	if (src_mb->msgsMaxCnt == 0)
	{
		release_kspinlock(&(src_mb->lk));
		return E_MB_NOT_EXIST;
	}

	kernel_msg = LIST_FIRST(&(src_mb->messages));
	LIST_REMOVE(&(src_mb->messages), kernel_msg);
	src_mb->msgsCnt--;
	if (!LIST_EMPTY(&(src_mb->blockedSenders.queue)))
		wakeup_one(&(src_mb->blockedSenders));

	release_kspinlock(&(src_mb->lk));

	// now we have the message but it's in the kernel mem

//	msg->length = kernel_msg->length;
//	msg->receiverID = kernel_msg->receiverID;
//	msg->senderID = kernel_msg->senderID;
//	msg->type = kernel_msg->type;
//
//	for(int i=0; i<MSG_MAX_SIZE; i++){
//		msg->data[i] = kernel_msg->data[i];
//	}

	copy_message(kernel_msg, msg);

	kfree(kernel_msg);

	return 0;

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

	acquire_kspinlock(&mailbox_list_lock);
	struct Mailbox* cur;
	LIST_FOREACH(cur, &mailbox_list, Mailbox) {
	    if(cur->ownerID == proc->env_id && !strcmp(mailboxName, cur->name)) {
	    	release_kspinlock(&mailbox_list_lock);
	    	return E_MB_EXIST;
		}
	}

	if(LIST_SIZE(&mailbox_list) >= MB_MAX_LIST_SIZE) {
		release_kspinlock(&mailbox_list_lock);
		return E_MB_LIST_FULL;
	}

	acquire_kspinlock(&(proc->mailboxHandles.handleslock));
	struct MailboxHandle* mb_handle = allocate_mailbox_handle(proc);
	release_kspinlock(&(proc->mailboxHandles.handleslock));
	if(mb_handle == NULL) {
		release_kspinlock(&mailbox_list_lock);
		return E_MB_HANDLES_FULL;
	}

	struct Mailbox* mailbox = kmalloc(sizeof(struct Mailbox));
	if(mailbox == NULL) {
		acquire_kspinlock(&(proc->mailboxHandles.handleslock));
		free_mailbox_handle(proc, mb_handle);
		release_kspinlock(&(proc->mailboxHandles.handleslock));
		release_kspinlock(&mailbox_list_lock);
		return E_NO_MEM;
	}

	memset(mailbox->senders, 0, sizeof(mailbox->senders));
	memset(mailbox->receivers, 0, sizeof(mailbox->receivers));
	mailbox->ownerID = proc->env_id;
	strcpy(mailbox->name, mailboxName);
	LIST_INIT(&(mailbox->messages));
	mailbox->msgsCnt = 0;
	mailbox->msgsMaxCnt = MB_MAX_MESSAGES;
	init_channel(&(mailbox->blockedSenders), proc->prog_name);
	init_channel(&(mailbox->blockedReceivers), proc->prog_name);
	init_kspinlock(&(mailbox->lk), proc->prog_name);

	mb_handle->mailboxVA = (uint32)mailbox;
	mb_handle->connectionType = MB_OWNER;

	LIST_INSERT_TAIL(&(mailbox_list), mailbox);
	release_kspinlock(&mailbox_list_lock);

	acquire_kspinlock(&(proc->mailboxHandles.handleslock));
	LIST_INSERT_TAIL(&(proc->mailboxHandles.mailbox_handles_list), mb_handle);
	release_kspinlock(&(proc->mailboxHandles.handleslock));

	return (int)((uint32)mb_handle & ~(1U << 31));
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

//void notify_blocked_procs(struct Channel* chan, struct Mailbox* mb, uint8 msg_type) {
//	struct Env* proc = NULL;
//	LIST_FOREACH(proc, &(chan->queue), Env) {
//		struct Mailbox* proc_mb = proc->myMailBox;
//		if(proc_mb == NULL) continue;
//		struct Message* msg = kmalloc(sizeof(struct Message));
//		if(msg == NULL) {
//			continue;
//		}
//		acquire_kspinlock(&(proc_mb->lk));
//		if(proc_mb->msgsCnt >= proc_mb->msgsMaxCnt) {
//			release_kspinlock(&(proc_mb->lk));
//			kfree(msg);
//			continue;
//		}
//		memset(msg, 0, sizeof(struct Message));
//		msg->type = msg_type;
//		msg->senderID = mb->ownerID;
//		msg->receiverID = proc->env_id;
//		msg->length = 0;
//		LIST_INSERT_TAIL(&(proc_mb->messages), msg);
//		proc_mb->msgsCnt++;
//		release_kspinlock(&(proc_mb->lk));
//	}
//}
void notify_blocked_procs(struct Channel *chan, uint32 ownerID, uint8 msg_type) {
	struct Env* processes[MB_MAX_SENDERS + 1];
	int sz = 0;

	acquire_kspinlock(&(ProcessQueues.qlock));
	struct Env* p = NULL;
	LIST_FOREACH(p, &(chan->queue), Env) {
//		if(sz < MB_MAX_SENDERS + 1) {
		processes[sz] = p;
		sz++;
//		}
	}
	release_kspinlock(&(ProcessQueues.qlock));

	for(int i = 0; i < sz; i++) {
		struct Env* proc = processes[i];
		if(proc == NULL) continue;
		struct Mailbox* proc_mb = proc->myMailBox;
		if(proc_mb == NULL) continue;
		if(proc_mb->msgsCnt >= proc_mb->msgsMaxCnt) continue;

		struct Message* msg = kmalloc(sizeof(struct Message));
		if(msg == NULL) continue;
		msg->senderID = ownerID;
		msg->receiverID = proc->env_id;
		msg->type = msg_type;
		msg->length = 0;

		bool sent = 0;
		acquire_kspinlock(&(proc_mb->lk));
		if(proc_mb == proc->myMailBox
				&& proc_mb->msgsMaxCnt > 0
				&& proc_mb->msgsCnt < proc_mb->msgsMaxCnt) {
			LIST_INSERT_TAIL(&(proc_mb->messages), msg);
			proc_mb->msgsCnt++;
			sent = 1;
		}
		release_kspinlock(&(proc_mb->lk));

		if (sent) wakeup_one(&(proc_mb->blockedReceivers));
		else kfree(msg);
	}
}
//void notify_blocked_procs(struct Channel* chan, struct Mailbox* mb, uint8 msg_type) {
//	if (chan == NULL || LIST_EMPTY(&(chan->queue)))
//		return;
//
//	acquire_kspinlock(&ProcessQueues.qlock);
//	struct Env* proc = NULL;
//	LIST_FOREACH(proc, &(chan->queue), Env) {
//		struct Mailbox* proc_mb = proc->myMailBox;
//		if (proc_mb == NULL)
//			continue;
//
//		if(proc_mb->msgsMaxCnt == 0 || proc_mb->msgsCnt >= proc_mb->msgsMaxCnt)
//			continue;
//
//		struct Message* msg = kmalloc(sizeof(struct Message));
//		if (msg == NULL) {
//			continue;
//		}
//
//		msg->type = msg_type;
//		msg->senderID = mb->ownerID;
//		msg->receiverID = proc->env_id;
//		msg->length = 0;
//
//		acquire_kspinlock(&(proc_mb->lk));
//		LIST_INSERT_TAIL(&(proc_mb->messages), msg);
//		proc_mb->msgsCnt++;
//		release_kspinlock(&(proc_mb->lk));
//	}
//	release_kspinlock(&ProcessQueues.qlock);
//}
int sys_ipc_delete_mailbox(uint32 mailboxHandle)
{
	//TODO: [PROJECT'26.IM#5] IPC#2 - [2] sys_ipc_delete_mailbox
	//Your code is here
	struct Mailbox* mb = NULL;
	int get_mb = ipc_get_mailbox(mailboxHandle, &mb, MB_OWNER);
	if(get_mb) return get_mb;

	struct Env* owner_proc = get_cpu_proc();
	if(owner_proc == NULL) return E_MB_OPER_FAILED;

	acquire_kspinlock(&mailbox_list_lock);
	LIST_REMOVE(&mailbox_list, mb);
	release_kspinlock(&mailbox_list_lock);

	struct MessagesList tmp_msgs;
	LIST_INIT(&tmp_msgs);

	acquire_kspinlock(&(mb->lk));
	tmp_msgs = mb->messages;
	LIST_INIT(&(mb->messages));
	uint32 ownerID = mb->ownerID;
	mb->msgsCnt = 0;
	mb->msgsMaxCnt = 0;
	mb->ownerID = 0;
	mb->name[0] = '\0';
	release_kspinlock(&(mb->lk));

	for(int i = 0; i < MB_MAX_SENDERS; i++) {
	    uint32 id = mb->senders[i];
		if(!id) continue;
		mb->senders[i] = 0;
		struct Env* proc = NULL;
		if(envid2env(id, &proc, 0) || proc == NULL) continue;
		remove_mailbox_handle(proc, mb);
	}
	for(int i = 0; i < MB_MAX_RECEIVERS; i++) {
	    uint32 id = mb->receivers[i];
		if(!id) continue;
		mb->receivers[i] = 0;
		struct Env* proc = NULL;
		if(envid2env(id, &proc, 0) || proc == NULL) continue;
		remove_mailbox_handle(proc, mb);
	}

	remove_mailbox_handle(owner_proc, mb);

	notify_blocked_procs(&(mb->blockedSenders), ownerID, MSG_SEND_INV_MB);
	notify_blocked_procs(&(mb->blockedReceivers), ownerID, MSG_RCV_INV_MB);

	wakeup_all(&(mb->blockedSenders));
	wakeup_all(&(mb->blockedReceivers));

	while(!LIST_EMPTY(&(tmp_msgs))) {
	    struct Message* msg = LIST_FIRST(&(tmp_msgs));
		LIST_REMOVE(&tmp_msgs, msg);
		kfree(msg);
	}
	kfree(mb);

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
	acquire_kspinlock(&mailbox_list_lock);
	LIST_FOREACH(cur, &(mailbox_list), Mailbox) {
	    if(cur->ownerID == ownerID && !strcmp(cur->name, mailboxName)) {
			mb = cur;
			break;
		}
	}
	if(mb == NULL) {
		release_kspinlock(&mailbox_list_lock);
		return E_MB_NOT_EXIST;
	}
	acquire_kspinlock(&(mb->lk));
	release_kspinlock(&mailbox_list_lock);

	if(mb->msgsMaxCnt == 0) {
		release_kspinlock(&(mb->lk));
		return E_MB_NOT_EXIST;
	}
	if(mb->ownerID == proc->env_id) {
	    release_kspinlock(&(mb->lk));
	    return E_MB_INV_REQUEST;
	}

	int free_sender = -1, free_receiver = -1;

	for(int i = 0; i < MB_MAX_SENDERS; i++) {
	    uint32 id = mb->senders[i];
	    if(!id) {
	    	if(free_sender == -1) free_sender = i;
	    	continue;
	    }
		if(id == proc->env_id) {
    		release_kspinlock(&(mb->lk));
    		return E_MB_ENV_CONNECTED;
		}
	}

	for(int i = 0; i < MB_MAX_RECEIVERS; i++) {
	    uint32 id = mb->receivers[i];
		if(!id) {
			if(free_receiver == -1) free_receiver = i;
			continue;
		}
		if(id == proc->env_id) {
            release_kspinlock(&(mb->lk));
		    return E_MB_ENV_CONNECTED;
		}
	}

	acquire_kspinlock(&(proc->mailboxHandles.handleslock));
	if(LIST_EMPTY(&(proc->__fmbhl__))) {
		release_kspinlock(&(proc->mailboxHandles.handleslock));
		release_kspinlock(&(mb->lk));
		return E_MB_HANDLES_FULL;
	}
	if(connectType == MB_SENDER && free_sender == -1) {
		release_kspinlock(&(proc->mailboxHandles.handleslock));
		release_kspinlock(&(mb->lk));
		return E_MB_OPER_FAILED;
	}
	if(connectType == MB_RECEIVER && free_receiver == -1) {
		release_kspinlock(&(proc->mailboxHandles.handleslock));
		release_kspinlock(&(mb->lk));
		return E_MB_OPER_FAILED;
	}

	struct MailboxHandle* mailbox_handle = allocate_mailbox_handle(proc);
	mailbox_handle->mailboxVA = (uint32)mb;
	mailbox_handle->connectionType = connectType;
	LIST_INSERT_TAIL(&(proc->mailboxHandles.mailbox_handles_list), mailbox_handle);
	release_kspinlock(&(proc->mailboxHandles.handleslock));

	if(connectType == MB_SENDER) mb->senders[free_sender] = proc->env_id;
	else if(connectType == MB_RECEIVER) mb->receivers[free_receiver] = proc->env_id;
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
	mailboxHandle &= ~(1U << 31);

	struct Mailbox* mb = (struct Mailbox*)mb_handle->mailboxVA;
	if(mb == NULL) {
		release_kspinlock(&(proc->mailboxHandles.handleslock));
		return E_MB_NOT_EXIST;
	}

	uint8 connectType = mb_handle->connectionType;
	if(connectType == MB_OWNER) {
		release_kspinlock(&(proc->mailboxHandles.handleslock));
		return E_MB_INV_REQUEST;
	}
	release_kspinlock(&(proc->mailboxHandles.handleslock));

	acquire_kspinlock(&(mb->lk));
	if(proc->env_id == mb->ownerID) {
	    release_kspinlock(&(mb->lk));
		return E_MB_INV_REQUEST;
	}

	if(connectType == MB_SENDER) {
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
		    release_kspinlock(&(mb->lk));
			return E_MB_INV_REQUEST;
		}
	} else if(connectType == MB_RECEIVER) {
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
		    release_kspinlock(&(mb->lk));
			return E_MB_INV_REQUEST;
		}
	} else {
	    release_kspinlock(&(mb->lk));
		return E_MB_INV_REQUEST;
	}
	release_kspinlock(&(mb->lk));

	acquire_kspinlock(&(proc->mailboxHandles.handleslock));
	if(mb_handle->mailboxVA == (uint32)mb) {
		LIST_REMOVE(&(proc->mailboxHandles.mailbox_handles_list), mb_handle);
		free_mailbox_handle(proc, mb_handle);
	}
	release_kspinlock(&(proc->mailboxHandles.handleslock));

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

	struct Message* local_msg = NULL;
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

		struct Mailbox* local_mb = receiver->myMailBox;
		if(local_msg == NULL) {
		    local_msg = kmalloc(sizeof(struct Message));
		    if(local_msg == NULL) {
		    	failed++;
		    	continue;
		    }
		    copy_message(msg, local_msg);
		}

		acquire_kspinlock(&(local_mb->lk));
		if(local_mb->msgsMaxCnt == 0 || local_mb->msgsCnt >= local_mb->msgsMaxCnt) {
		    failed++;
			release_kspinlock(&(local_mb->lk));
			continue;
		}

		LIST_INSERT_TAIL(&(receiver->myMailBox->messages), local_msg);
		local_mb->msgsCnt++;
		release_kspinlock(&(local_mb->lk));

		wakeup_one(&(local_mb->blockedReceivers));
		local_msg = NULL;
	}
	if(local_msg != NULL)
		kfree(local_msg);

	return failed;
	//Comment the following line
	// panic("sys_ipc_broadcast() is not implemented yet...!!");
}
