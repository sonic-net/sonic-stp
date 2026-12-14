/*
 * Copyright 2026 Cisco Systems, Inc.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * RSTP translation unit include bundle. Presence of this guard also tells
 * stp_netlink.h / stp_main.h to skip the unified stp_inc.h.
 */

#ifndef __RSTP_INC_H__
#define __RSTP_INC_H__

#include "applog.h"
#include "avl.h"
#include "bitmap.h"
#include "stp_netlink.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <sched.h>
#include <signal.h>
#include <search.h>
#include <pthread.h>
#include <sys/socket.h>
#include <event2/event.h>
#include <sys/un.h>
#include <assert.h>
#include <linux/filter.h>
#include <linux/if_packet.h>
#include <arpa/inet.h>

#include "stp_debug.h"
#include "l2.h"
#include "stp_timer.h"
#include "stp_intf.h"
#include "stp_common.h"
#include "stp_ipc.h"
#include "stp.h"
#include "stp_main.h"
#include "stp_externs.h"
#include "stp_dbsync.h"

#include "rstp.h"
#include "rstp_externs.h"

#endif /* __RSTP_INC_H__ */
