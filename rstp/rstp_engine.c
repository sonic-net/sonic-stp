/*
 * Copyright 2026 Cisco Systems, Inc.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * IEEE 802.1D-2004 clause 17 state machines for one spanning-tree instance.
 */

#include "rstp_priv.h"

static void rstp_set_selected_tree(void);
static void rstp_updt_roles(void);
static void rstp_port_state_transition(PORT_ID port);
static void rstp_topology_change(PORT_ID port);
static void rstp_port_transmit(PORT_ID port);
static void rstp_protocol_migration(PORT_ID port);
static void rstp_port_information(PORT_ID port);
static enum rstp_rcv_info rstp_rcv_info(RstpPort *p, uint8_t flags, uint8_t type);
static bool rstp_prt_step(PORT_ID port);

static int rstp_prio_cmp(const RstpPrioVector *a, const RstpPrioVector *b)
{
    int c = rstp_bridge_id_cmp(&a->root, &b->root);
    if (c)
        return c;
    if (a->root_path_cost < b->root_path_cost)
        return -1;
    if (a->root_path_cost > b->root_path_cost)
        return 1;
    c = rstp_bridge_id_cmp(&a->designated, &b->designated);
    if (c)
        return c;
    if (a->designated_port < b->designated_port)
        return -1;
    if (a->designated_port > b->designated_port)
        return 1;
    if (a->bridge_port < b->bridge_port)
        return -1;
    if (a->bridge_port > b->bridge_port)
        return 1;
    return 0;
}

static bool rstp_same_bridge(const RstpBridgeId *a, const RstpBridgeId *b)
{
    return rstp_bridge_id_cmp(a, b) == 0;
}

static void rstp_copy_prio(RstpPrioVector *d, const RstpPrioVector *s)
{
    *d = *s;
}

static void rstp_copy_times(RstpTimes *d, const RstpTimes *s)
{
    *d = *s;
}

static bool rstp_times_ne(const RstpTimes *a, const RstpTimes *s)
{
    return memcmp(a, s, sizeof(*a)) != 0;
}

static void rstp_build_bridge_priority(RstpBridge *br)
{
    memset(&br->bridgePriority, 0, sizeof(br->bridgePriority));
    br->bridgePriority.root = br->bridge_id;
    br->bridgePriority.root_path_cost = 0;
    br->bridgePriority.designated = br->bridge_id;
    br->bridgePriority.designated_port = 0;
    br->bridgePriority.bridge_port = 0;
}

static void rstp_compute_designated(RstpPort *p, RstpBridge *br)
{
    rstp_copy_prio(&p->designatedPriority, &br->rootPriority);
    p->designatedPriority.designated = br->bridge_id;
    p->designatedPriority.designated_port = p->port_id;
    p->designatedPriority.bridge_port = p->port_id;
    rstp_copy_times(&p->designatedTimes, &br->rootTimes);
    if (br->rootPortId == BAD_PORT_ID)
        p->designatedTimes.message_age = 0;
    else
        p->designatedTimes.message_age = (uint8_t)(br->rootTimes.message_age + 1);
}

/* IEEE 17.19 / 17.21: Mine info is the designated vector, never an all-zero priority. */
static void rstp_seed_mine_vector(RstpPort *p, RstpBridge *br)
{
    rstp_build_bridge_priority(br);
    if (!br->active) {
        rstp_copy_prio(&br->rootPriority, &br->bridgePriority);
        rstp_copy_times(&br->rootTimes, &br->bridgeTimes);
        br->rootPortId = BAD_PORT_ID;
    }
    rstp_compute_designated(p, br);
    rstp_copy_prio(&p->portPriority, &p->designatedPriority);
    rstp_copy_times(&p->portTimes, &p->designatedTimes);
    p->infoIs = RSTP_INFO_MINE;
}

static bool rstp_all_synced(RstpBridge *br, PORT_ID skip)
{
    RstpPort *self = rstp_port(skip);
    PORT_ID p;

    if (!self)
        return false;
    for (p = port_mask_get_first_port(br->enable_mask);
         p != BAD_PORT_ID;
         p = port_mask_get_next_port(br->enable_mask, p)) {
        RstpPort *x = rstp_port(p);
        if (!x)
            continue;
        if (!x->selected || x->role != x->selectedRole || x->updtInfo)
            return false;
        switch (self->role) {
        case RSTP_ROLE_ROOT:
        case RSTP_ROLE_ALTERNATE:
            if (x->role != RSTP_ROLE_ROOT && !x->synced)
                return false;
            break;
        case RSTP_ROLE_DESIGNATED:
            if (x != self && !x->synced)
                return false;
            break;
        default:
            return false;
        }
    }
    return true;
}

static bool rstp_re_rooted(RstpBridge *br, PORT_ID skip)
{
    PORT_ID p;

    for (p = port_mask_get_first_port(br->enable_mask);
         p != BAD_PORT_ID;
         p = port_mask_get_next_port(br->enable_mask, p)) {
        RstpPort *x = rstp_port(p);
        if (!x || p == skip)
            continue;
        if (x->rrWhile)
            return false;
    }
    return true;
}

static void rstp_set_sync_tree(RstpBridge *br)
{
    PORT_ID p;
    for (p = port_mask_get_first_port(br->enable_mask);
         p != BAD_PORT_ID;
         p = port_mask_get_next_port(br->enable_mask, p)) {
        RstpPort *x = rstp_port(p);
        if (x)
            x->sync = true;
    }
}

static void rstp_set_reroot_tree(RstpBridge *br)
{
    PORT_ID p;
    for (p = port_mask_get_first_port(br->enable_mask);
         p != BAD_PORT_ID;
         p = port_mask_get_next_port(br->enable_mask, p)) {
        RstpPort *x = rstp_port(p);
        if (x)
            x->reRoot = true;
    }
}

static void rstp_set_tc_prop_tree(RstpBridge *br, PORT_ID skip)
{
    PORT_ID p;
    for (p = port_mask_get_first_port(br->enable_mask);
         p != BAD_PORT_ID;
         p = port_mask_get_next_port(br->enable_mask, p)) {
        RstpPort *x = rstp_port(p);
        if (x && p != skip)
            x->tcProp = true;
    }
}

static void rstp_new_tc_while(RstpPort *p, RstpBridge *br)
{
    uint8_t hello = p->portTimes.hello_time ? p->portTimes.hello_time : br->rootTimes.hello_time;
    uint8_t max_age = p->portTimes.max_age ? p->portTimes.max_age : br->rootTimes.max_age;
    uint8_t fwd = p->portTimes.forward_delay ? p->portTimes.forward_delay : br->rootTimes.forward_delay;

    if (!p->tcWhile) {
        if (p->sendRSTP)
            p->tcWhile = (uint16_t)(hello + 1);
        else
            p->tcWhile = (uint16_t)(max_age + fwd);
        p->newInfo = true;
    }
}

/* IEEE 17.21.8 */
static bool rstp_better_or_same_info(RstpPort *p, enum rstp_info_origin new_info)
{
    if (p->infoIs != new_info)
        return false;
    if (new_info == RSTP_INFO_MINE)
        return rstp_prio_cmp(&p->designatedPriority, &p->portPriority) <= 0;
    if (new_info == RSTP_INFO_RECEIVED)
        return rstp_prio_cmp(&p->msgPriority, &p->portPriority) <= 0;
    return false;
}

/* IEEE 17.21.11 */
static void rstp_record_proposal(RstpPort *p, uint8_t flags, uint8_t type)
{
    uint8_t wire_role = (uint8_t)((flags & RSTP_FLAG_ROLE_MASK) >> RSTP_FLAG_ROLE_SHIFT);

    if (type == RSTP_BPDU_TYPE && wire_role == RSTP_WIRE_ROLE_DESG &&
        (flags & RSTP_FLAG_PROPOSAL))
        p->proposed = true;
}

/* IEEE 17.21.9 */
static void rstp_record_agreement(RstpPort *p, uint8_t flags)
{
    RstpBridge *br = rstp_bridge();

    p->agreed = false;
    if (br && br->forceVersion >= RSTP_VERSION_ID &&
        (flags & RSTP_FLAG_AGREEMENT) && p->operPointToPoint) {
        p->agreed = true;
        p->proposing = false;
    }
}

/* IEEE 17.21.10 */
static void rstp_record_dispute(RstpPort *p, uint8_t flags)
{
    if (flags & RSTP_FLAG_LEARNING) {
        p->agreed = false;
        p->disputed = true;
    }
}

/* IEEE 17.21.17 */
static void rstp_set_tc_flags(RstpPort *p, uint8_t flags, uint8_t type)
{
    if (type == TCN_BPDU_TYPE) {
        p->rcvdTcn = true;
        return;
    }
    if (flags & RSTP_FLAG_TC)
        p->rcvdTc = true;
    if (flags & RSTP_FLAG_TCA)
        p->rcvdTcAck = true;
}

static enum rstp_rcv_info rstp_rcv_info(RstpPort *p, uint8_t flags, uint8_t type)
{
    RstpBridge *br = rstp_bridge();
    int cmp;
    uint8_t wire_role;

    if (type == TCN_BPDU_TYPE)
        return RSTP_RCV_OTHER;

    cmp = rstp_prio_cmp(&p->msgPriority, &p->portPriority);
    wire_role = (uint8_t)((flags & RSTP_FLAG_ROLE_MASK) >> RSTP_FLAG_ROLE_SHIFT);

    /* Config has no role bits; RSTP superior/repeat only from a Designated sender. */
    if (type == CONFIG_BPDU_TYPE || wire_role == RSTP_WIRE_ROLE_DESG) {
        if (cmp < 0) {
            /* Drop circulating stale vectors that reuse this bridge MAC with an old priority. */
            if (br && memcmp(p->msgPriority.root.mac, br->bridge_id.mac, 6) == 0 &&
                !rstp_same_bridge(&p->msgPriority.root, &br->bridge_id))
                return RSTP_RCV_OTHER;
            return RSTP_RCV_SUPERIOR;
        }
        if (cmp == 0 && rstp_times_ne(&p->msgTimes, &p->portTimes))
            return RSTP_RCV_SUPERIOR;
        if (cmp > 0 &&
            rstp_same_bridge(&p->msgPriority.designated, &p->portPriority.designated) &&
            p->msgPriority.designated_port == p->portPriority.designated_port)
            return RSTP_RCV_SUPERIOR;
        if (cmp == 0 && p->infoIs == RSTP_INFO_RECEIVED)
            return RSTP_RCV_REPEATED;
        if (cmp > 0)
            return RSTP_RCV_INFERIOR_DESIGNATED;
        return RSTP_RCV_OTHER;
    }
    if (type == RSTP_BPDU_TYPE &&
        (wire_role == RSTP_WIRE_ROLE_ROOT || wire_role == RSTP_WIRE_ROLE_ALT) &&
        cmp >= 0)
        return RSTP_RCV_INFERIOR_ROOT_ALT;
    return RSTP_RCV_OTHER;
}

static void rstp_updt_rcvd_info_while(RstpPort *p)
{
    int remaining = (int)p->portTimes.max_age - (int)p->portTimes.message_age;
    if (remaining > 3 * p->portTimes.hello_time)
        p->rcvdInfoWhile = (uint16_t)(3 * p->portTimes.hello_time);
    else if (remaining > 0)
        p->rcvdInfoWhile = (uint16_t)remaining;
    else
        p->rcvdInfoWhile = 0;
}

static void rstp_clear_reselect(RstpBridge *br)
{
    PORT_ID p;
    for (p = port_mask_get_first_port(br->control_mask);
         p != BAD_PORT_ID;
         p = port_mask_get_next_port(br->control_mask, p)) {
        RstpPort *x = rstp_port(p);
        if (x)
            x->reselect = false;
    }
}

/* Role selection only walks control_mask. A port taken off the mask must
 * force reselect on the ports that remain. */
static void rstp_tree_reselect(RstpBridge *br)
{
    PORT_ID p;

    for (p = port_mask_get_first_port(br->control_mask);
         p != BAD_PORT_ID;
         p = port_mask_get_next_port(br->control_mask, p)) {
        RstpPort *x = rstp_port(p);
        if (!x)
            continue;
        x->reselect = true;
        x->selected = false;
    }
}

static void rstp_set_selected_tree(void)
{
    RstpBridge *br = rstp_bridge();
    PORT_ID p;

    if (!br)
        return;
    for (p = port_mask_get_first_port(br->control_mask);
         p != BAD_PORT_ID;
         p = port_mask_get_next_port(br->control_mask, p)) {
        RstpPort *x = rstp_port(p);
        if (x && x->reselect)
            return;
    }
    for (p = port_mask_get_first_port(br->control_mask);
         p != BAD_PORT_ID;
         p = port_mask_get_next_port(br->control_mask, p)) {
        RstpPort *x = rstp_port(p);
        if (x)
            x->selected = true;
    }
}

static void rstp_updt_roles(void)
{
    RstpBridge *br = rstp_bridge();
    PORT_ID p, best_port = BAD_PORT_ID;
    RstpPrioVector best;

    if (!br)
        return;
    rstp_build_bridge_priority(br);
    rstp_copy_prio(&best, &br->bridgePriority);
    best_port = BAD_PORT_ID;

    /*
     * IEEE 17.21.25:
     * Received from self → Backup (not a root candidate).
     * Other Received → Alternate, then the best of those is Root.
     */
    for (p = port_mask_get_first_port(br->enable_mask);
         p != BAD_PORT_ID;
         p = port_mask_get_next_port(br->enable_mask, p)) {
        RstpPort *x = rstp_port(p);
        RstpPrioVector cand;

        if (!x)
            continue;
        x->updtInfo = false;
        if (x->infoIs != RSTP_INFO_RECEIVED)
            continue;
        if (rstp_same_bridge(&x->portPriority.designated, &br->bridge_id)) {
            x->selectedRole = RSTP_ROLE_BACKUP;
            continue;
        }
        x->selectedRole = RSTP_ROLE_ALTERNATE;
        rstp_copy_prio(&cand, &x->portPriority);
        cand.root_path_cost += x->path_cost;
        cand.bridge_port = x->port_id;
        if (rstp_prio_cmp(&cand, &best) < 0) {
            rstp_copy_prio(&best, &cand);
            best_port = p;
        }
    }

    rstp_copy_prio(&br->rootPriority, &best);
    br->rootPortId = best_port;
    br->root_path_cost = best.root_path_cost;
    if (best_port != BAD_PORT_ID && rstp_port(best_port)) {
        rstp_port(best_port)->selectedRole = RSTP_ROLE_ROOT;
        rstp_copy_times(&br->rootTimes, &rstp_port(best_port)->portTimes);
    } else {
        rstp_copy_times(&br->rootTimes, &br->bridgeTimes);
    }

    for (p = port_mask_get_first_port(br->control_mask);
         p != BAD_PORT_ID;
         p = port_mask_get_next_port(br->control_mask, p)) {
        RstpPort *x = rstp_port(p);

        if (!x)
            continue;
        rstp_compute_designated(x, br);

        if (p != br->rootPortId) {
            switch (x->infoIs) {
            case RSTP_INFO_DISABLED:
                x->selectedRole = RSTP_ROLE_DISABLED;
                break;
            case RSTP_INFO_AGED:
                x->selectedRole = RSTP_ROLE_DESIGNATED;
                x->updtInfo = true;
                break;
            case RSTP_INFO_MINE:
                x->selectedRole = RSTP_ROLE_DESIGNATED;
                if (rstp_prio_cmp(&x->portPriority, &x->designatedPriority) != 0 ||
                    rstp_times_ne(&x->portTimes, &x->designatedTimes))
                    x->updtInfo = true;
                break;
            case RSTP_INFO_RECEIVED:
                if (rstp_prio_cmp(&x->designatedPriority, &x->portPriority) < 0) {
                    x->selectedRole = RSTP_ROLE_DESIGNATED;
                    x->updtInfo = true;
                }
                break;
            default:
                break;
            }
        }

        if (!x->portEnabled)
            x->selectedRole = RSTP_ROLE_DISABLED;

        if (x->root_guard && x->selectedRole == RSTP_ROLE_ROOT) {
            x->root_inconsistent = true;
            x->selectedRole = RSTP_ROLE_DESIGNATED;
            start_timer(&x->root_protect_timer, 0);
        }

        x->reselect = false;
        x->selected = true;
    }
}

static void rstp_become_discarding(RstpPort *p)
{
    p->learn = false;
    p->forward = false;
}

static bool rstp_prt_step(PORT_ID port)
{
    RstpBridge *br = rstp_bridge();
    RstpPort *p = rstp_port(port);
    uint16_t hello;
    uint16_t fwd;

    if (!br || !p || !p->selected || p->updtInfo)
        return false;

    hello = br->rootTimes.hello_time ? br->rootTimes.hello_time : RSTP_DEFAULT_HELLO;
    fwd = br->rootTimes.forward_delay ? br->rootTimes.forward_delay : RSTP_DEFAULT_FWD_DELAY;

    if (p->role != p->selectedRole) {
        if (p->selectedRole == RSTP_ROLE_DISABLED ||
            p->selectedRole == RSTP_ROLE_ALTERNATE ||
            p->selectedRole == RSTP_ROLE_BACKUP) {
            rstp_become_discarding(p);
            p->role = p->selectedRole;
            return true;
        }
        if (p->selectedRole == RSTP_ROLE_ROOT)
            p->rrWhile = fwd;
        p->role = p->selectedRole;
        return true;
    }

    if (p->role == RSTP_ROLE_DISABLED) {
        if (p->fdWhile != br->rootTimes.max_age || p->sync || p->reRoot || !p->synced) {
            p->fdWhile = br->rootTimes.max_age;
            p->synced = true;
            p->rrWhile = 0;
            p->sync = false;
            p->reRoot = false;
            rstp_become_discarding(p);
            return true;
        }
        return false;
    }

    if (p->role == RSTP_ROLE_ALTERNATE || p->role == RSTP_ROLE_BACKUP) {
        if (p->role == RSTP_ROLE_BACKUP && p->rbWhile != (uint16_t)(2 * hello)) {
            p->rbWhile = (uint16_t)(2 * hello);
            return true;
        }
        if (p->fdWhile != fwd || p->sync || p->reRoot || !p->synced) {
            p->fdWhile = fwd;
            p->synced = true;
            p->rrWhile = 0;
            p->sync = false;
            p->reRoot = false;
            rstp_become_discarding(p);
            return true;
        }
        if (p->role == RSTP_ROLE_ALTERNATE) {
            if (p->proposed && !p->agree) {
                rstp_set_sync_tree(br);
                p->proposed = false;
                return true;
            }
            if ((rstp_all_synced(br, port) && !p->agree) || (p->proposed && p->agree)) {
                p->proposed = false;
                p->agree = true;
                p->newInfo = true;
                return true;
            }
        }
        return false;
    }

    /* Root or Designated */
    if (p->proposed && !p->agree) {
        rstp_set_sync_tree(br);
        p->proposed = false;
        return true;
    }

    if (p->role == RSTP_ROLE_DESIGNATED &&
        !p->forward && !p->agreed && !p->proposing && !p->operEdge) {
        p->proposing = true;
        p->newInfo = true;
        return true;
    }

    if ((p->role == RSTP_ROLE_DESIGNATED &&
         ((!p->learning && !p->forwarding && !p->synced) ||
          (p->operEdge && !p->synced))) ||
        (p->agreed && !p->synced) ||
        (p->sync && p->synced)) {
        if (p->role != RSTP_ROLE_ROOT)
            p->rrWhile = 0;
        p->synced = true;
        p->sync = false;
        return true;
    }

    if (p->role == RSTP_ROLE_ROOT && p->rrWhile != fwd) {
        p->rrWhile = fwd;
        return true;
    }

    if (p->role == RSTP_ROLE_ROOT && !p->forward && p->rbWhile == 0 && !p->reRoot) {
        rstp_set_reroot_tree(br);
        return true;
    }

    if (p->reRoot &&
        ((p->role == RSTP_ROLE_ROOT && p->forward) ||
         (p->role == RSTP_ROLE_DESIGNATED && p->rrWhile == 0))) {
        p->reRoot = false;
        return true;
    }

    if (p->role != RSTP_ROLE_ROOT &&
        (p->learn || p->forward) &&
        !p->operEdge &&
        ((p->sync && !p->synced) || (p->reRoot && p->rrWhile != 0) || p->disputed)) {
        rstp_become_discarding(p);
        p->fdWhile = fwd;
        p->disputed = false;
        return true;
    }

    if (p->role == RSTP_ROLE_ROOT && p->disputed) {
        rstp_become_discarding(p);
        p->fdWhile = fwd;
        p->rbWhile = (uint16_t)(3 * hello);
        p->disputed = false;
        return true;
    }

    {
        bool alls = rstp_all_synced(br, port);
        bool rerooted = (p->role == RSTP_ROLE_ROOT) ? rstp_re_rooted(br, port) : false;

        if ((p->role == RSTP_ROLE_DESIGNATED && (p->proposed || !p->agree) && alls) ||
            (p->role != RSTP_ROLE_DESIGNATED &&
             ((alls && !p->agree) || (p->proposed && p->agree)))) {
            p->proposed = false;
            p->agree = true;
            p->sync = false;
            p->newInfo = true;
            return true;
        }

        if (p->role == RSTP_ROLE_ROOT && !p->learn &&
            (p->fdWhile == 0 ||
             (rerooted && p->rbWhile == 0 && br->forceVersion >= RSTP_VERSION_ID))) {
            p->learn = true;
            p->fdWhile = fwd;
            return true;
        }
        if (p->role == RSTP_ROLE_DESIGNATED && !p->learn &&
            (p->fdWhile == 0 || p->agreed || p->operEdge) &&
            (p->rrWhile == 0 || !p->reRoot) && !p->sync) {
            p->learn = true;
            p->fdWhile = fwd;
            return true;
        }
        if (p->learn && !p->forward) {
            if (p->role == RSTP_ROLE_ROOT &&
                (p->fdWhile == 0 ||
                 (rerooted && p->rbWhile == 0 && br->forceVersion >= RSTP_VERSION_ID))) {
                p->forward = true;
                p->fdWhile = 0;
                return true;
            }
            if (p->role == RSTP_ROLE_DESIGNATED &&
                (p->fdWhile == 0 || p->agreed || p->operEdge) &&
                (p->rrWhile == 0 || !p->reRoot) && !p->sync) {
                p->forward = true;
                p->fdWhile = 0;
                p->agreed = p->sendRSTP;
                return true;
            }
        }
    }
    return false;
}

static void rstp_port_state_transition(PORT_ID port)
{
    RstpPort *p = rstp_port(port);
    RstpBridge *br = rstp_bridge();
    enum L2_PORT_STATE st;

    if (!p)
        return;
    if (p->learn && !p->learning)
        p->learning = true;
    if (!p->learn)
        p->learning = false;
    if (p->forward && !p->forwarding) {
        p->forwarding = true;
        p->forward_transitions++;
    }
    if (!p->forward)
        p->forwarding = false;

    if (p->root_inconsistent)
        st = BLOCKING;
    else if (!p->portEnabled)
        st = DISABLED;
    else if (p->forwarding)
        st = FORWARDING;
    else if (p->learning)
        st = LEARNING;
    else
        st = BLOCKING;

    if (p->fdbFlush) {
        if (p->operEdge)
            p->fdbFlush = false;
        else {
            rstp_flush_fdb(port);
            p->fdbFlush = false;
        }
    }

    if (st != p->hw_state) {
        p->hw_state = st;
        if (br && is_member(br->control_mask, port) &&
            !vlanmask_is_clear(&p->vlans))
            rstp_sync_port_state(port, st);
    }
    if (!br || !is_member(br->control_mask, port))
        return;
    rstp_sync_port(port);
}

static void rstp_topology_change(PORT_ID port)
{
    RstpBridge *br = rstp_bridge();
    RstpPort *p = rstp_port(port);
    bool active_role;

    if (!br || !p)
        return;

    active_role = (p->role == RSTP_ROLE_ROOT || p->role == RSTP_ROLE_DESIGNATED);

    if (!active_role || p->operEdge) {
        p->rcvdTc = p->rcvdTcn = p->rcvdTcAck = p->tcProp = false;
        p->tcm_active = false;
        if (!active_role) {
            p->tcWhile = 0;
            p->tcAck = false;
        }
        return;
    }

    /* IEEE 17.31 DETECTED: first transition to forwarding on a non-edge active port. */
    if (p->forward && !p->tcm_active && !p->operEdge) {
        rstp_new_tc_while(p, br);
        rstp_set_tc_prop_tree(br, port);
        p->newInfo = true;
        p->tcm_active = true;
    }

    if (p->rcvdTcn) {
        rstp_new_tc_while(p, br);
        if (p->role == RSTP_ROLE_DESIGNATED)
            p->tcAck = true;
        rstp_set_tc_prop_tree(br, port);
        p->rcvdTcn = false;
    }
    if (p->rcvdTc) {
        rstp_new_tc_while(p, br);
        if (p->role == RSTP_ROLE_DESIGNATED)
            p->tcAck = true;
        rstp_set_tc_prop_tree(br, port);
        p->rcvdTc = false;
    }
    if (p->rcvdTcAck) {
        p->tcWhile = 0;
        p->rcvdTcAck = false;
    }
    if (p->tcProp && !p->operEdge) {
        rstp_new_tc_while(p, br);
        p->fdbFlush = true;
        p->tcProp = false;
    }
}

static void rstp_port_transmit(PORT_ID port)
{
    RstpPort *p = rstp_port(port);
    RstpBridge *br = rstp_bridge();
    uint8_t hello;

    if (!br || !p || !p->portEnabled)
        return;
    /* IEEE 17.23: transmit only after selected && !updtInfo. */
    if (!p->selected || p->updtInfo)
        return;

    hello = p->portTimes.hello_time ? p->portTimes.hello_time :
            (br->rootTimes.hello_time ? br->rootTimes.hello_time : RSTP_DEFAULT_HELLO);

    if (p->helloWhen == 0) {
        p->newInfo = p->newInfo ||
                     (p->role == RSTP_ROLE_DESIGNATED) ||
                     (p->role == RSTP_ROLE_ROOT && p->tcWhile != 0);
        p->helloWhen = hello;
    }
    if (p->txCount >= br->txHoldCount || p->helloWhen == 0)
        return;
    if (p->sendRSTP) {
        if (p->newInfo || p->tcAck)
            rstp_bpdu_tx_rstp(port);
        return;
    }
    if (!p->newInfo)
        return;
    if (p->role == RSTP_ROLE_DESIGNATED)
        rstp_bpdu_tx_config(port);
    else if (p->role == RSTP_ROLE_ROOT)
        rstp_bpdu_tx_tcn(port);
}

static void rstp_protocol_migration(PORT_ID port)
{
    RstpBridge *br = rstp_bridge();
    RstpPort *p = rstp_port(port);

    if (!br || !p)
        return;
    if (p->mcheck) {
        p->mcheck = false;
        p->sendRSTP = (br->forceVersion >= RSTP_VERSION_ID);
        p->mdelayWhile = RSTP_MIGRATE_TIME;
        p->rcvdRSTP = p->rcvdSTP = false;
        return;
    }
    if (p->mdelayWhile)
        return;
    if (p->rcvdSTP && p->sendRSTP) {
        p->sendRSTP = false;
        p->mdelayWhile = RSTP_MIGRATE_TIME;
        p->rcvdSTP = false;
        return;
    }
    if (p->rcvdRSTP && !p->sendRSTP && br->forceVersion >= RSTP_VERSION_ID) {
        p->sendRSTP = true;
        p->mdelayWhile = RSTP_MIGRATE_TIME;
        p->rcvdRSTP = false;
    }
}

/* IEEE 17.21 DISABLED. engine_run only walks control_mask, so join/leave
 * must apply this when the port is taken off the mask. */
static void rstp_port_info_disabled(RstpPort *p)
{
    p->rcvdMsg = false;
    p->proposing = false;
    p->proposed = false;
    p->agree = false;
    p->agreed = false;
    p->rcvdInfoWhile = 0;
    p->infoIs = RSTP_INFO_DISABLED;
    p->reselect = true;
    p->selected = false;
}

static void rstp_port_information(PORT_ID port)
{
    RstpPort *p = rstp_port(port);
    RstpBridge *br = rstp_bridge();
    uint8_t flags;
    uint8_t type;

    if (!p || !br)
        return;

    if (!p->portEnabled) {
        if (p->infoIs != RSTP_INFO_DISABLED)
            rstp_port_info_disabled(p);
        return;
    }

    if (p->infoIs == RSTP_INFO_DISABLED) {
        p->infoIs = RSTP_INFO_AGED;
        p->reselect = true;
        p->selected = false;
        return;
    }

    /* IEEE 17.21 UPDATE: betterorsameInfo uses designated vs port before the copy. */
    if (p->updtInfo && p->selected) {
        p->proposed = false;
        p->proposing = false;
        p->agreed = p->agreed && rstp_better_or_same_info(p, RSTP_INFO_MINE);
        p->synced = p->synced && p->agreed;
        p->updtInfo = false;
        p->infoIs = RSTP_INFO_MINE;
        rstp_copy_prio(&p->portPriority, &p->designatedPriority);
        rstp_copy_times(&p->portTimes, &p->designatedTimes);
        p->newInfo = true;
    }

    if (p->infoIs == RSTP_INFO_RECEIVED && p->rcvdInfoWhile == 0 &&
        !p->updtInfo && !p->rcvdMsg) {
        p->infoIs = RSTP_INFO_AGED;
        p->reselect = true;
        p->selected = false;
        return;
    }

    if (!p->rcvdMsg || p->updtInfo)
        return;

    flags = p->rx_flags;
    type = p->rx_type;
    p->rcvdInfo = rstp_rcv_info(p, flags, type);

    if (p->rcvdInfo == RSTP_RCV_SUPERIOR) {
        if (p->root_guard) {
            p->root_inconsistent = true;
            start_timer(&p->root_protect_timer, 0);
            p->rcvdMsg = false;
            return;
        }
        p->agreed = false;
        p->proposing = false;
        rstp_record_proposal(p, flags, type);
        rstp_set_tc_flags(p, flags, type);
        p->agree = p->agree && rstp_better_or_same_info(p, RSTP_INFO_RECEIVED);
        rstp_record_agreement(p, flags);
        p->synced = p->synced && p->agreed;
        rstp_copy_prio(&p->portPriority, &p->msgPriority);
        rstp_copy_times(&p->portTimes, &p->msgTimes);
        rstp_updt_rcvd_info_while(p);
        p->infoIs = RSTP_INFO_RECEIVED;
        p->reselect = true;
        p->selected = false;
    } else if (p->rcvdInfo == RSTP_RCV_REPEATED) {
        rstp_record_proposal(p, flags, type);
        rstp_set_tc_flags(p, flags, type);
        rstp_record_agreement(p, flags);
        rstp_updt_rcvd_info_while(p);
    } else if (p->rcvdInfo == RSTP_RCV_INFERIOR_ROOT_ALT) {
        rstp_record_agreement(p, flags);
        rstp_set_tc_flags(p, flags, type);
    } else if (p->rcvdInfo == RSTP_RCV_INFERIOR_DESIGNATED) {
        rstp_record_dispute(p, flags);
    } else if (type == TCN_BPDU_TYPE) {
        p->rcvdTcn = true;
    }

    p->rcvdMsg = false;
}

static void rstp_record_msg(PORT_ID port, const RstpPrioVector *vec, const RstpTimes *times,
                            uint8_t flags, uint8_t type, uint8_t version)
{
    RstpPort *p = rstp_port(port);

    if (!p)
        return;
    p->rcvdBpdu = true;
    p->rcvdMsg = true;
    p->rx_bpdu++;
    if (type == RSTP_BPDU_TYPE) {
        p->rcvdRSTP = true;
        p->rx_rstp++;
    } else {
        p->rcvdSTP = true;
        if (type == TCN_BPDU_TYPE)
            p->rx_tcn++;
        else
            p->rx_config++;
    }
    if (vec)
        rstp_copy_prio(&p->msgPriority, vec);
    if (times)
        rstp_copy_times(&p->msgTimes, times);
    if (vec)
        p->msgPriority.bridge_port = p->port_id;
    p->rx_flags = flags;
    p->rx_type = type;
    p->operEdge = false;
    rstp_port_information(port);
    (void)version;
}

void rstp_engine_run(void)
{
    RstpBridge *br = rstp_bridge();
    PORT_ID p;
    int pass;

    if (!br || !br->active)
        return;

    for (pass = 0; pass < 4; pass++) {
        bool any_reselect = false;

        for (p = port_mask_get_first_port(br->control_mask);
             p != BAD_PORT_ID;
             p = port_mask_get_next_port(br->control_mask, p)) {
            RstpPort *x = rstp_port(p);
            if (x && x->reselect)
                any_reselect = true;
        }
        if (any_reselect) {
            rstp_clear_reselect(br);
            rstp_updt_roles();
            rstp_set_selected_tree();
            rstp_sync_instance();
        }

        for (p = port_mask_get_first_port(br->control_mask);
             p != BAD_PORT_ID;
             p = port_mask_get_next_port(br->control_mask, p))
            rstp_port_information(p);
        for (p = port_mask_get_first_port(br->control_mask);
             p != BAD_PORT_ID;
             p = port_mask_get_next_port(br->control_mask, p))
            rstp_protocol_migration(p);
        {
            int n = 0;
            bool more;

            do {
                more = false;
                for (p = port_mask_get_first_port(br->control_mask);
                     p != BAD_PORT_ID;
                     p = port_mask_get_next_port(br->control_mask, p)) {
                    if (rstp_prt_step(p))
                        more = true;
                }
                n++;
            } while (more && n < 32);
        }
        for (p = port_mask_get_first_port(br->control_mask);
             p != BAD_PORT_ID;
             p = port_mask_get_next_port(br->control_mask, p))
            rstp_port_state_transition(p);
        for (p = port_mask_get_first_port(br->control_mask);
             p != BAD_PORT_ID;
             p = port_mask_get_next_port(br->control_mask, p))
            rstp_topology_change(p);
        for (p = port_mask_get_first_port(br->control_mask);
             p != BAD_PORT_ID;
             p = port_mask_get_next_port(br->control_mask, p))
            rstp_topology_change(p);
        for (p = port_mask_get_first_port(br->control_mask);
             p != BAD_PORT_ID;
             p = port_mask_get_next_port(br->control_mask, p))
            rstp_port_transmit(p);

        any_reselect = false;
        for (p = port_mask_get_first_port(br->control_mask);
             p != BAD_PORT_ID;
             p = port_mask_get_next_port(br->control_mask, p)) {
            RstpPort *x = rstp_port(p);
            if (x && x->reselect)
                any_reselect = true;
        }
        if (!any_reselect)
            break;
    }
}

void rstp_engine_begin(void)
{
    RstpBridge *br = rstp_bridge();
    PORT_ID p;

    if (!br)
        return;
    br->active = true;
    rstp_bridge_id_from_mac(&br->bridge_id, br->priority, &g_stp_base_mac_addr);
    rstp_build_bridge_priority(br);
    rstp_copy_prio(&br->rootPriority, &br->bridgePriority);
    rstp_copy_times(&br->rootTimes, &br->bridgeTimes);
    br->rootPortId = BAD_PORT_ID;
    for (p = port_mask_get_first_port(br->control_mask);
         p != BAD_PORT_ID;
         p = port_mask_get_next_port(br->control_mask, p)) {
        RstpPort *x = rstp_port(p);
        if (!x)
            continue;
        x->sendRSTP = (br->forceVersion >= RSTP_VERSION_ID);
        x->mcheck = true;
        x->reselect = true;
        x->selected = false;
        rstp_seed_mine_vector(x, br);
        x->updtInfo = true;
        x->newInfo = true;
        x->helloWhen = br->bridgeTimes.hello_time;
        x->fdWhile = br->bridgeTimes.forward_delay;
        x->tcm_active = false;
    }
    rstp_engine_run();
    rstp_sync_instance();
}

void rstp_engine_halt(void)
{
    RstpBridge *br = rstp_bridge();
    PORT_ID p;

    if (!br)
        return;
    br->active = false;
    for (p = 0; p < g_max_stp_port; p++) {
        RstpPort *x = rstp_port(p);
        if (!x)
            continue;
        x->portEnabled = false;
        x->role = RSTP_ROLE_DISABLED;
        x->selectedRole = RSTP_ROLE_DISABLED;
        x->forwarding = x->learning = false;
        x->root_inconsistent = false;
        x->hw_state = DISABLED;
        rstp_sync_delete_port(p);
    }
    rstp_sync_delete_instance();
    for (p = 0; p < g_max_stp_port; p++)
        rstp_port_release(p);
    if (br->control_mask)
        clear_mask(br->control_mask);
    if (br->enable_mask)
        clear_mask(br->enable_mask);
    vlanmask_clear_all(&br->vlan_mask);
}

void rstp_engine_port_selected(PORT_ID port, bool enable)
{
    RstpBridge *br = rstp_bridge();
    RstpPort *p;

    if (!br)
        return;
    p = rstp_port_ensure(port);
    if (!p)
        return;
    if (enable) {
        bool joining = !is_member(br->control_mask, port);

        set_mask_bit(br->control_mask, port);
        p->portEnabled = stp_intf_is_port_up(port);
        if (p->portEnabled)
            set_mask_bit(br->enable_mask, port);
        /* A later STP_PORT SET (cost/priority/edge) must not reseed Mine. */
        if (joining) {
            rstp_port_info_disabled(p);
            p->sendRSTP = (br->forceVersion >= RSTP_VERSION_ID);
            p->mcheck = true;
            p->operEdge = p->adminEdge;
            p->port_id = rstp_encode_port_id(p->port_priority, port);
            if (!p->path_cost)
                p->path_cost = stp_intf_get_path_cost(port);
            rstp_seed_mine_vector(p, br);
            p->infoIs = RSTP_INFO_MINE;
            p->updtInfo = true;
            p->newInfo = true;
            p->reselect = true;
            p->selected = false;
            p->helloWhen = br->bridgeTimes.hello_time;
            p->fdWhile = br->bridgeTimes.forward_delay;
            p->tcm_active = false;
            p->sync = false;
            p->reRoot = false;
            p->disputed = false;
            /* RstpPort is reused; leftover agreed/forward skip discarding. */
            p->learn = p->forward = false;
            p->learning = p->forwarding = false;
            p->root_inconsistent = false;
            p->hw_state = DISABLED;
        }
    } else {
        clear_mask_bit(br->control_mask, port);
        clear_mask_bit(br->enable_mask, port);
        p->portEnabled = false;
        p->role = RSTP_ROLE_DISABLED;
        p->selectedRole = RSTP_ROLE_DISABLED;
        rstp_port_info_disabled(p);
        p->sync = false;
        p->reRoot = false;
        p->disputed = false;
        p->learn = p->forward = false;
        p->learning = p->forwarding = false;
        p->root_inconsistent = false;
        p->hw_state = DISABLED;
        rstp_sync_delete_port(port);
        rstp_tree_reselect(br);
    }
    rstp_engine_run();
}

void rstp_engine_link(PORT_ID port, bool up)
{
    RstpBridge *br = rstp_bridge();
    RstpPort *p = rstp_port(port);

    if (!br || !p)
        return;
    p->portEnabled = up && is_member(br->control_mask, port);
    if (p->portEnabled)
        set_mask_bit(br->enable_mask, port);
    else
        clear_mask_bit(br->enable_mask, port);
    p->reselect = true;
    p->selected = false;
    if (p->portEnabled) {
        p->mcheck = true;
        p->operEdge = p->adminEdge;
        rstp_seed_mine_vector(p, br);
        p->updtInfo = true;
        p->newInfo = true;
        p->helloWhen = br->bridgeTimes.hello_time;
        p->fdWhile = br->bridgeTimes.forward_delay;
        p->tcm_active = false;
    }
    rstp_engine_run();
}

void rstp_engine_rx_frame(PORT_ID port, const uint8_t *frame, uint32_t len)
{
    uint8_t type = 0, version = 0, flags = 0;
    RstpPrioVector vec;
    RstpTimes times;
    RstpBridge *br = rstp_bridge();
    RstpPort *p = rstp_port(port);

    if (!br || !is_member(br->control_mask, port) || !p || !p->portEnabled)
        return;
    memset(&vec, 0, sizeof(vec));
    memset(&times, 0, sizeof(times));
    if (!rstp_bpdu_parse(frame, len, &type, &version, &flags, &vec, &times))
        return;
    rstp_record_msg(port, (type == TCN_BPDU_TYPE) ? NULL : &vec,
                    (type == TCN_BPDU_TYPE) ? NULL : &times,
                    flags, type, version);
    rstp_engine_run();
}

void rstp_engine_tick(void)
{
    RstpBridge *br = rstp_bridge();
    PORT_ID p;
    bool second = false;
    bool run = false;

    if (!br || !br->active)
        return;
    g_rstp.tick_accum++;

    if (g_rstp.tick_accum >= RSTP_TICKS_PER_SECOND) {
        g_rstp.tick_accum = 0;
        second = true;
    }

    for (p = port_mask_get_first_port(br->control_mask);
         p != BAD_PORT_ID;
         p = port_mask_get_next_port(br->control_mask, p)) {
        RstpPort *x = rstp_port(p);
        if (!x)
            continue;
        if (x->root_inconsistent &&
            timer_expired(&x->root_protect_timer,
                          STP_SECONDS_TO_TICKS(stp_global.root_protect_timeout))) {
            x->root_inconsistent = false;
            x->reselect = true;
            run = true;
        }
        if (!second)
            continue;
        if (x->txCount)
            x->txCount--;
        if (x->helloWhen)
            x->helloWhen--;
        if (!x->helloWhen && x->autoEdge && !x->operEdge && x->rx_bpdu == 0 &&
            x->tx_bpdu >= 2) {
            x->operEdge = true;
            run = true;
        }
        if (x->fdWhile)
            x->fdWhile--;
        if (x->mdelayWhile)
            x->mdelayWhile--;
        if (x->rbWhile)
            x->rbWhile--;
        if (x->rrWhile)
            x->rrWhile--;
        if (x->tcWhile)
            x->tcWhile--;
        if (x->rcvdInfoWhile) {
            x->rcvdInfoWhile--;
            if (!x->rcvdInfoWhile && x->infoIs == RSTP_INFO_RECEIVED) {
                x->infoIs = RSTP_INFO_AGED;
                x->reselect = true;
                x->selected = false;
            }
        }
    }
    if (second || run)
        rstp_engine_run();
}

void rstp_engine_apply_bridge_times(uint8_t hello, uint8_t max_age, uint8_t fwd)
{
    RstpBridge *br = rstp_bridge();
    if (!br)
        return;
    if (hello)
        br->bridgeTimes.hello_time = hello;
    if (max_age)
        br->bridgeTimes.max_age = max_age;
    if (fwd)
        br->bridgeTimes.forward_delay = fwd;
    if (br->rootPortId == BAD_PORT_ID)
        rstp_copy_times(&br->rootTimes, &br->bridgeTimes);
    else {
        PORT_ID p;
        for (p = port_mask_get_first_port(br->control_mask);
             p != BAD_PORT_ID;
             p = port_mask_get_next_port(br->control_mask, p)) {
            RstpPort *x = rstp_port(p);
            if (x) {
                x->reselect = true;
                x->selected = false;
            }
        }
        rstp_engine_run();
    }
}

void rstp_engine_apply_priority(uint16_t priority)
{
    RstpBridge *br = rstp_bridge();
    PORT_ID p;

    if (!br)
        return;
    br->priority = priority;
    rstp_bridge_id_from_mac(&br->bridge_id, br->priority, &g_stp_base_mac_addr);
    for (p = port_mask_get_first_port(br->control_mask);
         p != BAD_PORT_ID;
         p = port_mask_get_next_port(br->control_mask, p)) {
        RstpPort *x = rstp_port(p);
        if (x) {
            x->reselect = true;
            x->selected = false;
        }
    }
    rstp_engine_run();
}

void rstp_engine_apply_path_cost(PORT_ID port, uint32_t cost)
{
    RstpPort *p = rstp_port_ensure(port);
    if (!p)
        return;
    p->path_cost = cost ? cost : stp_intf_get_path_cost(port);
    p->reselect = true;
    rstp_engine_run();
}

void rstp_engine_apply_port_priority(PORT_ID port, uint16_t priority)
{
    RstpPort *p = rstp_port_ensure(port);
    if (!p)
        return;
    /* IEEE 802.1D: port priority 0..240 in steps of 16. 0 is valid (highest). */
    if (priority > 240)
        priority = RSTP_DEFAULT_PORT_PRIORITY;
    p->port_priority = (uint8_t)priority;
    p->port_id = rstp_encode_port_id(p->port_priority, port);
    p->reselect = true;
    rstp_engine_run();
}

void rstp_engine_apply_admin_edge(PORT_ID port, bool edge)
{
    RstpPort *p = rstp_port_ensure(port);
    if (!p)
        return;
    /* IEEE 17.20.1: adminEdge is config. operEdge is set from it only when
     * the admin value changes; a received BPDU (17.21) must be able to
     * clear operEdge without the next STP_PORT refresh putting it back. */
    if (p->adminEdge == edge)
        return;
    p->adminEdge = edge;
    p->operEdge = edge;
    rstp_engine_run();
}

void rstp_engine_apply_p2p(PORT_ID port, LINK_TYPE type)
{
    RstpPort *p = rstp_port_ensure(port);
    if (!p)
        return;
    p->operPointToPoint = (type != LINK_TYPE_SHARED);
    rstp_engine_run();
}

void rstp_engine_apply_root_guard(PORT_ID port, bool enable)
{
    RstpPort *p = rstp_port_ensure(port);
    if (!p)
        return;
    p->root_guard = enable;
    if (!enable)
        p->root_inconsistent = false;
}
