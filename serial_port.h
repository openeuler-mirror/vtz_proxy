/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2012-2023. All rights reserved.
 * Licensed under the Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *     http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FIT FOR A PARTICULAR
 * PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

#ifndef __SERIAL_PORT_H__
#define __SERIAL_PORT_H__
#include <sys/types.h>
#include <pthread.h>
#include <stdbool.h>
#include <poll.h>
#include "tee_client_list.h"
#include "vm.h"

#define VTZ_CHAR_DEV            "/tmp/vm_vtz_sock"
#define SERIAL_PORT_NUM_MAX      64
#define BUF_LEN_MAX_RD           1024 *512
#define PATH_MAX_LEN             128
#define CHECK_TIME_SEC           2

struct serial_port_list {
    pthread_mutex_t lock;
    struct ListNode head;
};

struct serial_port_file {
    pthread_mutex_t lock;
    int sock;
    bool opened;
    bool released;
    bool reader_exited;
    int index;
    struct ListNode head;
    char *rd_buf;
    int buf_size;
    off_t offset;
    struct vm_file *vm_file;
};

int serial_port_list_init();
void serial_port_list_destroy();
int send_to_vm(struct serial_port_file *serial_port, void *packet_rsp, size_t size_rsp);
void *get_rd_buf(int serial_port_fd);
void *get_serial_port_file(int serial_port_fd);
void check_stat_serial_port();
void do_check_stat_serial_port();
int check_stat_serial_port_first();
void release_vm_file(struct serial_port_file *serial_port, int i);
bool serial_port_wait_reader(struct serial_port_file *serial_port);
#endif
