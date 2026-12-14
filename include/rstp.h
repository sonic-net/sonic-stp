/*
 * Copyright 2026 Cisco Systems, Inc.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * IEEE 802.1D-2004 clause 17 (802.1w) types for a single spanning tree.
 */

#ifndef __RSTP_H__
#define __RSTP_H__

#define RSTP_INSTANCE_ID                0
#define RSTP_TX_HOLD_COUNT              6
#define RSTP_MIGRATE_TIME               3
#define RSTP_DEFAULT_PRIORITY           STP_DFLT_PRIORITY
#define RSTP_DEFAULT_PORT_PRIORITY      STP_DFLT_PORT_PRIORITY
#define RSTP_DEFAULT_HELLO              STP_DFLT_HELLO_TIME
#define RSTP_DEFAULT_MAX_AGE            STP_DFLT_MAX_AGE
#define RSTP_DEFAULT_FWD_DELAY          STP_DFLT_FORWARD_DELAY
#define RSTP_TICKS_PER_SECOND           10  /* stptimer_100ms_tick */

/* APPL_DB role indices (must match mstp_role_string in stpsync). */
enum rstp_role {
    RSTP_ROLE_UNUSED = 0,
    RSTP_ROLE_ALTERNATE = 1,
    RSTP_ROLE_ROOT = 2,
    RSTP_ROLE_DESIGNATED = 3,
    RSTP_ROLE_BACKUP = 4,
    RSTP_ROLE_DISABLED = 5
};

enum rstp_info_origin {
    RSTP_INFO_DISABLED = 0,
    RSTP_INFO_RECEIVED,
    RSTP_INFO_MINE,
    RSTP_INFO_AGED
};

enum rstp_rcv_info {
    RSTP_RCV_SUPERIOR,
    RSTP_RCV_REPEATED,
    RSTP_RCV_INFERIOR_DESIGNATED,
    RSTP_RCV_INFERIOR_ROOT_ALT,
    RSTP_RCV_OTHER
};

/* IEEE 9.3.3 flag bits. */
#define RSTP_FLAG_TC        0x01
#define RSTP_FLAG_PROPOSAL  0x02
#define RSTP_FLAG_ROLE_MASK 0x0C
#define RSTP_FLAG_ROLE_SHIFT 2
#define RSTP_FLAG_LEARNING  0x10
#define RSTP_FLAG_FORWARDING 0x20
#define RSTP_FLAG_AGREEMENT 0x40
#define RSTP_FLAG_TCA       0x80
#define RSTP_WIRE_ROLE_ALT  1
#define RSTP_WIRE_ROLE_ROOT 2
#define RSTP_WIRE_ROLE_DESG 3

typedef struct {
    uint16_t identifier; /* host: 4-bit priority | 12-bit system id */
    uint8_t mac[6];
} RstpBridgeId;

typedef struct {
    RstpBridgeId root;
    uint32_t root_path_cost;
    RstpBridgeId designated;
    uint16_t designated_port; /* 4-bit prio | 12-bit number */
    uint16_t bridge_port;
} RstpPrioVector;

typedef struct {
    uint8_t message_age;
    uint8_t max_age;
    uint8_t hello_time;
    uint8_t forward_delay;
} RstpTimes;

typedef struct {
    /* 17.19 */
    bool agree;
    bool agreed;
    bool proposed;
    bool proposing;
    bool sync;
    bool synced;
    bool reRoot;
    bool rcvdMsg;
    bool rcvdBpdu;
    bool rcvdRSTP;
    bool rcvdSTP;
    bool rcvdTc;
    bool rcvdTcAck;
    bool rcvdTcn;
    bool tcAck;
    bool tcProp;
    bool updtInfo;
    bool reselect;
    bool selected;
    bool learn;
    bool learning;
    bool forward;
    bool forwarding;
    bool disputed;
    bool fdbFlush;
    bool newInfo;
    bool sendRSTP;
    bool mcheck;
    bool operEdge;
    bool adminEdge;
    bool autoEdge;
    bool operPointToPoint;
    bool portEnabled;
    bool tick;

    enum rstp_info_origin infoIs;
    enum rstp_rcv_info rcvdInfo;
    enum rstp_role role;
    enum rstp_role selectedRole;

    uint16_t fdWhile;
    uint16_t helloWhen;
    uint16_t mdelayWhile;
    uint16_t rbWhile;
    uint16_t rcvdInfoWhile;
    uint16_t rrWhile;
    uint16_t tcWhile;
    uint8_t txCount;
    uint8_t edgeDelayWhile;

    RstpPrioVector designatedPriority;
    RstpPrioVector msgPriority;
    RstpPrioVector portPriority;
    RstpTimes designatedTimes;
    RstpTimes msgTimes;
    RstpTimes portTimes;

    uint16_t port_id;       /* encoded port identifier */
    uint8_t port_priority;  /* 0..240 step 16, stored as encoded nibble value*16 */
    uint32_t path_cost;
    uint32_t forward_transitions;
    uint32_t tx_bpdu;
    uint32_t rx_bpdu;
    uint32_t rx_config;
    uint32_t rx_tcn;
    uint32_t rx_rstp;

    uint8_t rx_flags;
    uint8_t rx_type;
    bool tcm_active;

    bool root_guard;
    bool root_inconsistent;
    TIMER root_protect_timer;
    bool bpdu_guard_warned;

    enum L2_PORT_STATE hw_state;

    VLAN_MASK vlans;
    VLAN_ID untag_vlan;
} RstpPort;

typedef struct {
    bool active;
    uint8_t forceVersion; /* 2 = RSTP, 0 = STP */
    uint16_t priority;
    RstpBridgeId bridge_id;
    RstpPrioVector bridgePriority;
    RstpPrioVector rootPriority;
    RstpTimes bridgeTimes;
    RstpTimes rootTimes;
    PORT_ID rootPortId;
    uint32_t root_path_cost;
    uint8_t txHoldCount;
    PORT_MASK *control_mask;
    PORT_MASK *enable_mask;
    VLAN_MASK vlan_mask;
    RstpPort **ports;
} RstpBridge;

typedef struct {
    RstpBridge *bridge;
    uint8_t tick_accum;
    bool debug_on;
} RstpSystem;

extern RstpSystem g_rstp;

#endif /* __RSTP_H__ */
