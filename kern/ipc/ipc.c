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

void copy_message(struct Message * src, struct Message * dest){
	dest->type = src->type;
	dest->receiverID = src->receiverID;
	dest->senderID = src->senderID;
	dest->length = 0;
	memset(dest->data, 0, sizeof(dest->data));
	if(dest->type == MSG_DATA){
		dest->length = src->length;
		for(int i=0; i<dest->length; i++){
			dest->data[i] = src->data[i];
		}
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


	acquire_kspinlock(&ProcessQueues.qlock);
	int blocked_cnt = queue_size(&(mb->blockedSenders.queue));
	release_kspinlock(&ProcessQueues.qlock);

	if(blocked_cnt){
		struct Env **blocked_senders = (struct Env **)kmalloc(blocked_cnt * sizeof(struct Env *));
		if(blocked_senders != NULL){
			acquire_kspinlock(&ProcessQueues.qlock);
			int j=0;
			struct Env *s = NULL;
			LIST_FOREACH(s, &(mb->blockedSenders.queue), Env){
				if(j<blocked_cnt)
					blocked_senders[j++] = s;
			}
			release_kspinlock(&ProcessQueues.qlock);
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
	panic("ipc_get_mailbox() is not implemented yet...!!");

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
	if (src_mb->msgsCnt == 0)
		wakeup_all(&(src_mb->blockedSenders));
	else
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
	//Comment the following line
	panic("sys_ipc_create_mailbox() is not implemented yet...!!");
}

int sys_ipc_delete_mailbox(uint32 mailboxHandle)
{
	//TODO: [PROJECT'26.IM#5] IPC#2 - [2] sys_ipc_delete_mailbox
	//Your code is here
	//Comment the following line
	panic("sys_ipc_delete_mailbox() is not implemented yet...!!");
}

int sys_ipc_connect(uint32 ownerID, char *mailboxName, uint8 connectType)
{
	//TODO: [PROJECT'26.IM#5] IPC#2 - [3] sys_ipc_connect
	//Your code is here
	//Comment the following line
	panic("sys_ipc_connect() is not implemented yet...!!");
}

int sys_ipc_disconnect(uint32 mailboxHandle)
{
	//TODO: [PROJECT'26.IM#5] IPC#2 - [4] sys_ipc_disconnect
	//Your code is here
	//Comment the following line
	panic("sys_ipc_disconnect() is not implemented yet...!!");
}

int sys_ipc_broadcast(uint32 destMailboxHandle, struct Message *msg)
{
	//TODO: [PROJECT'26.IM#5] IPC#2 - [7] sys_ipc_broadcast
	//Your code is here
	//Comment the following line
	panic("sys_ipc_broadcast() is not implemented yet...!!");
}
