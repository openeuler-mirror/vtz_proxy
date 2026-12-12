#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>

#include "errno.h"
#include "vm.h"
#include "agent.h"
#include "thread_pool.h"
#include "comm_structs.h"
#include "serial_port.h"

extern ThreadPool g_pool;
extern TimeOut g_time_out[THREAD_POOL_SIZE];
extern int g_private_dev_fd;
extern struct serial_port_list g_serial_list;

#define VM_DESTROY_WAIT_MAX_CNT 2000
#define VM_DESTROY_WAIT_INTERVAL_US 5000

LIST_DECLARE(g_vm_list);
pthread_mutex_t g_mutex_vm = PTHREAD_MUTEX_INITIALIZER;

void add_session_list(int ptzfd, struct vm_file *vm_fp, TC_NS_ClientContext *clicontext)
{
    struct fd_file *fd_p = NULL;
    struct session *sessionp = NULL;
    fd_p = find_fd_file(ptzfd, vm_fp);
    if (!fd_p) {
        tloge("found the fd %d 's fd_file failed\n", ptzfd);
        return;
    }
    sessionp = (struct session *)malloc(sizeof(struct session)); 
    if (!sessionp) {
        tloge("malloc session for fd %d failed\n", ptzfd);
        return;
    }
    sessionp->session_id = clicontext->session_id;
    ListInit(&sessionp->head);
    pthread_mutex_lock(&fd_p->session_lock);
    ListInsertTail(&fd_p->session_head, &sessionp->head);
    pthread_mutex_unlock(&fd_p->session_lock);
}

static void do_remove_session(unsigned int session_id, struct fd_file *fd_p)
{
    struct ListNode *ptr = NULL;
    struct ListNode *n = NULL;
    if (!fd_p) {
        tloge("fd_file is null\n");
        return ;
    }
    pthread_mutex_lock(&fd_p->session_lock);
    if (!LIST_EMPTY(&fd_p->session_head)) {
        LIST_FOR_EACH_SAFE(ptr, n, &fd_p->session_head) {
            struct session *sp = CONTAINER_OF(ptr, struct session, head);
            if (sp->session_id == session_id) {
                ListRemoveEntry(&(sp->head));
                free(sp);
            }
        }
    }
    pthread_mutex_unlock(&fd_p->session_lock);
}

void remove_session(int ptzfd, int session_id, struct vm_file *vm_fp)
{
    struct fd_file *fd_p = NULL;
    if (!vm_fp) {
        tloge("vm_file is null\n");
        return;
    }
    fd_p = find_fd_file(ptzfd, vm_fp);
    if (!fd_p) {
        tloge("found the fd %d 's fd_file failed\n", ptzfd);
        return;
    }
    do_remove_session(session_id, fd_p);
}

struct fd_file *find_fd_file(int ptzfd, struct vm_file *vm_fp)
{
    struct ListNode *ptr = NULL;
    struct fd_file *fd_p = NULL;
    int bfind = 0;
    if (!vm_fp) {
        tloge("vm_file is null\n");
        return NULL;
    }
    pthread_mutex_lock(&vm_fp->fd_lock);
    if (!LIST_EMPTY(&vm_fp->fds_head)) {
        LIST_FOR_EACH(ptr, &vm_fp->fds_head) {
            fd_p = CONTAINER_OF(ptr, struct fd_file, head);
            if (fd_p->ptzfd == ptzfd) {
                bfind = 1;
                break;
            }
        }
    }
    pthread_mutex_unlock(&vm_fp->fd_lock);
    if (bfind)
        return fd_p;

    return NULL;
}

void add_fd_list(int fd, uint32_t fd_type, struct vm_file *vm_fp)
{
    struct fd_file *fd_p;
    if (!vm_fp) {
        tloge("add fd_file failed, vm_fp is NULL\n");
        return;
    }
    fd_p = (struct fd_file *)malloc(sizeof(struct fd_file));
    if (!fd_p) {
        tloge("malloc fd_file failed\n");
        return;
    }
    fd_p->ptzfd = fd;
    fd_p->fd_type = fd_type;
    fd_p->agent.vmaddr = NULL;
    fd_p->agent.thd = 0;
    pthread_mutex_init(&fd_p->session_lock, NULL);
    ListInit(&fd_p->session_head);
    ListInit(&fd_p->head);

    pthread_mutex_lock(&vm_fp->fd_lock);
    ListInsertTail(&vm_fp->fds_head, &fd_p->head);
    pthread_mutex_unlock(&vm_fp->fd_lock);
}

static void do_remove_fd(struct fd_file *fd_p)
{
    struct ListNode *ptr = NULL;
    struct ListNode *n = NULL;
    unsigned long buf[2] = {0};
    int ret = -1;

    pthread_mutex_lock(&fd_p->session_lock);
    if (!LIST_EMPTY(&fd_p->session_head)) {
        LIST_FOR_EACH_SAFE(ptr, n, &fd_p->session_head) {
            struct session *sp = CONTAINER_OF(ptr, struct session, head);
            ListRemoveEntry(&(sp->head));
            free(sp);
        }
    }
    pthread_mutex_unlock(&fd_p->session_lock);

    if(fd_p->agent.vmaddr) {        
        buf[0] = fd_p->agent.args.id;
        ret = ioctl(fd_p->ptzfd, TC_NS_CLIENT_IOCTL_UNREGISTER_AGENT, buf);
        if (ret) {
            if(errno != EBUSY) {
                tloge("ioctl failed fd is %d ret is %d, error is %d, reason is %s, agent_args->args.id %x\n",\
                    fd_p->ptzfd, ret, errno, strerror(errno), fd_p->agent.args.id);
            }
        }
        fd_p->agent.vmaddr = NULL;
    }
    close(fd_p->ptzfd);
    free(fd_p);
}

int remove_fd(int ptzfd, struct vm_file *vm_fp)
{
    struct ListNode *ptr = NULL;
    struct ListNode *next_ptr = NULL;
    struct fd_file *fd_p = NULL;
    struct fd_file *dst_fd = NULL;

    if (!vm_fp) {
        tloge("vm_file is null\n");
        return -EINVAL;
    }

    pthread_mutex_lock(&vm_fp->fd_lock);
    if (!LIST_EMPTY(&vm_fp->fds_head)) {
        LIST_FOR_EACH_SAFE(ptr, next_ptr, &vm_fp->fds_head) {
            fd_p = CONTAINER_OF(ptr, struct fd_file, head);
            if (fd_p->ptzfd == ptzfd) {
                ListRemoveEntry(&fd_p->head);
                dst_fd = fd_p;
                break;
            }
        }
    }
    pthread_mutex_unlock(&vm_fp->fd_lock);

    if (dst_fd) {
         do_remove_fd(dst_fd);
    }

    return 0;
}

struct vm_file *create_vm_file(uint32_t cid)
{
    struct vm_file *tmp = NULL;
    pthread_mutex_lock(&g_mutex_vm);

    tlogd("create new vm_file for cid %d\n", cid);
    tmp = (struct vm_file *)malloc(sizeof(struct vm_file));
    if (!tmp) {
        tloge("Failed to allocate memory for vm_file\n");
        goto END;
    }
    pthread_mutex_init(&tmp->fd_lock, NULL);
    pthread_mutex_init(&tmp->shrd_mem_lock, NULL);
    pthread_mutex_init(&tmp->workers_lock, NULL);
    ListInit(&tmp->head);
    ListInit(&tmp->fds_head);
    ListInit(&tmp->shrd_mem_head);
    ListInit(&tmp->workers_head);

    tmp->vmpid = 0;
    tmp->nsid = 0;
    tmp->cid = cid;
    tmp->count = 0;
    tmp->is_destroying = false;
    ListInsertTail(&g_vm_list, &tmp->head);
END:
    pthread_mutex_unlock(&g_mutex_vm);
    return tmp;
}

static void unregister_nsid_vmid(struct vm_file * vm_file)
{
    int ret;
    if (vm_file->nsid == 0 || vm_file->vmpid == 0 || g_private_dev_fd <= 0) {
        return;
    }
    struct_vm_group_info vm_info;

    vm_info.vmid = vm_file->vmpid;
    vm_info.nsid = vm_file->nsid;
    ret = ioctl(g_private_dev_fd, TC_NS_CLIENT_IOCTL_UNREGISTER_VM_VMID_NSID, &vm_info);
    if (ret) {
        tloge("vtz UNregister nsid vmid failed, vmid = %d, nsid = %d, ret = %d\n", vm_info.vmid, vm_info.nsid, ret);
    }
    return;
}

bool wakeup_thread(struct vm_file * vm_file) {
    struct ListNode *ptr = NULL;
    struct ListNode *n = NULL;
    struct worker *worker_p = NULL;
    int result = -1;
    int wait_cnt = 0;
    do {
        pthread_mutex_lock(&vm_file->workers_lock);
        if (!LIST_EMPTY(&vm_file->workers_head)) {
            LIST_FOR_EACH_SAFE(ptr, n, &vm_file->workers_head) {
                worker_p = CONTAINER_OF(ptr, struct worker, head);
                result = pthread_kill(worker_p->tid, SIGUSR1);
                tlogd("kill thread id %lu in vmpid %u \n", worker_p->tid, vm_file->vmpid);
                if (result != 0) {
                    tloge("try to kill thread failed, ret %d, vmpid %u\n", result, vm_file->vmpid);
                }
            }
        }
        if (vm_file->count == 0) {
            pthread_mutex_unlock(&vm_file->workers_lock);
            return true;
        }
        unsigned long busy = vm_file->count;
        pthread_mutex_unlock(&vm_file->workers_lock);
        if (++wait_cnt >= VM_DESTROY_WAIT_MAX_CNT) {
            tloge("vmpid %u still has %lu busy workers after wait, give up freeing to avoid UAF\n",
                vm_file->vmpid, busy);
            return false;
        }
        usleep(VM_DESTROY_WAIT_INTERVAL_US);
    } while(1);
}

static void detach_serial_port(struct serial_port_file *serial_port)
{
    struct ListNode *ptr = NULL;
    struct serial_port_file *port = NULL;

    pthread_mutex_lock(&g_serial_list.lock);
    if (!LIST_EMPTY(&g_serial_list.head)) {
        LIST_FOR_EACH(ptr, &g_serial_list.head) {
            port = CONTAINER_OF(ptr, struct serial_port_file, head);
            if (port == serial_port) {
                ListRemoveEntry(&serial_port->head);
                break;
            }
        }
    }
    pthread_mutex_unlock(&g_serial_list.lock);
}

void *destroy_vm_file(void *args)
{
    struct ListNode *ptr = NULL;
    struct ListNode *n = NULL;
    struct fd_file *fd_p = NULL;
    struct serial_port_file * serial_port = (struct serial_port_file *)args;
    struct vm_file * vm_file = serial_port->vm_file;
    if (!vm_file)
        return NULL;

    pthread_mutex_lock(&vm_file->workers_lock);
    vm_file->is_destroying = true;
    pthread_mutex_unlock(&vm_file->workers_lock);
    bool quiesced = wakeup_thread(vm_file);
    /* A detached reader may still be running when release is triggered from an
     * external path (e.g. signal cleanup); wait it out before freeing memory. */
    bool reader_done = serial_port_wait_reader(serial_port);

    pthread_mutex_lock(&vm_file->fd_lock);
    if (!LIST_EMPTY(&vm_file->fds_head)) {
        LIST_FOR_EACH_SAFE(ptr, n, &vm_file->fds_head) {
            fd_p = CONTAINER_OF(ptr, struct fd_file, head);
            ListRemoveEntry(&fd_p->head);
            do_remove_fd(fd_p);
        }
    }
    pthread_mutex_unlock(&vm_file->fd_lock);

    /* Always unregister the vmid/nsid mapping, even if some worker is stuck. */
    unregister_nsid_vmid(vm_file);

    /* Remove from global serial list first so no one can reach it again. */
    detach_serial_port(serial_port);

    if (!quiesced || !reader_done) {
        /* Workers/reader may still dereference vm_file/serial_port, keep them alive. */
        tloge("vmpid %u destroy timeout, quiesced %d reader_done %d, skip freeing\n",
            vm_file->vmpid, quiesced, reader_done);
        return NULL;
    }

    serial_port->vm_file = NULL;
    serial_port->sock = -1;
    serial_port->opened = false;
    if (serial_port->rd_buf) {
        free(serial_port->rd_buf);
        serial_port->rd_buf = NULL;
    }
    pthread_mutex_lock(&g_mutex_vm);
    ListRemoveEntry(&(vm_file->head));
    free(vm_file);
    pthread_mutex_unlock(&g_mutex_vm);
    pthread_mutex_destroy(&serial_port->lock);
    free(serial_port);
    return NULL;
}

int set_start_time(pthread_t tid, int seq_num,
    struct serial_port_file *serial_port)
{
    int i;
    struct timeval cur_time;
    gettimeofday(&cur_time, NULL);
    pthread_mutex_lock(&g_pool.time_mutex);
    for (i = 0; i < THREAD_POOL_SIZE; i++) {
        if (g_time_out[i].flag == 0) {
            g_time_out[i].flag = 1;
            g_time_out[i].seq_num = seq_num;
            g_time_out[i].start_time = cur_time.tv_sec;
            g_time_out[i].tid = tid;
            g_time_out[i].serial_port = serial_port;
            break;
        }
    }
    pthread_mutex_unlock(&g_pool.time_mutex);
    return i;
}

void remove_start_time(int i)
{
    if (i >= THREAD_POOL_SIZE)
        return;
    pthread_mutex_lock(&g_pool.time_mutex);
    g_time_out[i].flag =0;
    g_time_out[i].seq_num = 0;
    g_time_out[i].start_time = 0;
    g_time_out[i].tid = 0;
    pthread_mutex_unlock(&g_pool.time_mutex);
}
