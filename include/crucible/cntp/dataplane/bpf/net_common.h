/* SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause */
/*
 * Userspace mirrors these layouts byte for byte over an mmapped map. Field
 * order, widths and padding are the shared contract.
 */

#ifndef __CRUCIBLE_CNTP_DATAPLANE_BPF_NET_COMMON_H
#define __CRUCIBLE_CNTP_DATAPLANE_BPF_NET_COMMON_H

#include "common.h"

#ifndef BPF_F_MMAPABLE
#define BPF_F_MMAPABLE (1U << 10)
#endif

#define CRUCIBLE_NET_TIMELINE_CAPACITY 4096
#define CRUCIBLE_NET_TIMELINE_MASK (CRUCIBLE_NET_TIMELINE_CAPACITY - 1)

enum crucible_net_event_kind {
    CRUCIBLE_NET_EVENT_PACING_SAMPLE = 1,
    CRUCIBLE_NET_EVENT_ECN_CE_SAMPLE = 2,
    CRUCIBLE_NET_EVENT_LOSS_SAMPLE = 3,
    CRUCIBLE_NET_EVENT_XDP_TIMESTAMP = 4,
    CRUCIBLE_NET_EVENT_SOCKET_BUDGET = 5,
    CRUCIBLE_NET_EVENT_ACK_CLOCK = 6,
    CRUCIBLE_NET_EVENT_BBR_MODEL = 7,
    CRUCIBLE_NET_EVENT_FQ_BUDGET = 8,
    CRUCIBLE_NET_EVENT_LLDP_RX = 9,
    CRUCIBLE_NET_EVENT_GOSSIP_FANOUT = 10,
};

struct crucible_net_flow_key {
    __u32 src_ip4;
    __u32 dst_ip4;
    __u16 src_port;
    __u16 dst_port;
    __u8 proto;
    __u8 _pad;
    __u16 _pad_tail;
};

/* The commit word holds the ticket of the write (the ring ticket of
 * perf/bpf/ring_ticket.h). A record fills one cache line. */
struct crucible_net_event {
    __u64 value0;
    __u64 value1;
    __u32 ifindex;
    __u16 queue_id;
    __u8 kind;
    __u8 _pad;
    __u64 ts_ns;
    __u64 commit;
    __u64 _pad8[3];
};

struct crucible_net_timeline {
    struct timeline_header hdr;
    struct crucible_net_event events[CRUCIBLE_NET_TIMELINE_CAPACITY];
};

/* Publishes event, or drops it and counts the drop (the ring ticket). The
 * commit word of event is not read. */
static __always_inline void crucible_net_publish_event(struct crucible_net_timeline* timeline,
                                                       struct crucible_net_event event) {
    __u64 idx = __sync_fetch_and_add(&timeline->hdr.write_idx, 1);
    struct crucible_net_event* slot = &timeline->events[idx & CRUCIBLE_NET_TIMELINE_MASK];

    if (!ring_take_slot(&slot->commit, idx, CRUCIBLE_NET_TIMELINE_CAPACITY, &timeline->hdr.dropped)) return;
    slot->value0 = event.value0;
    slot->value1 = event.value1;
    slot->ifindex = event.ifindex;
    slot->queue_id = event.queue_id;
    slot->kind = event.kind;
    slot->_pad = 0;
    slot->ts_ns = event.ts_ns;
    ring_give_slot(&slot->commit, idx);
}

#endif
