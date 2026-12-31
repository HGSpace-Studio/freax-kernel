/*
 * xHCI host controller driver for Freax.
 *
 * Scope: controller bring-up (command ring, event ring, DCBAA), USB2 device
 * enumeration, HID boot keyboard and HID boot mouse, plus port hotplug and
 * failed-slot recovery.  Every DMA structure is allocated from the buddy
 * allocator with alloc_zeroed_page() so the physical addresses passed to the
 * controller are real RAM addresses reachable through the direct map
 * (__pa(page_address(page))).  The earlier static-BSS rings used __pa() on
 * kernel-image addresses, which produced a non-RAM bus address and made the
 * controller fetch a reserved TRB (type 0, cycle 0).
 *
 * TRB layout note: the generic TRB control dword (bytes 12..15, "d3" here)
 * holds the TRB Type in bits 15:10, the flags and the Cycle bit in bit 0.
 * Commands therefore start with (type << 10) | cycle in d3, not in d0; d0/d1
 * carry the 64-bit parameter (e.g. the input-context physical address).
 *
 * Multi-device model: the command ring and the event ring are shared by the
 * whole controller, but every HID device owns its slot, EP0 ring, interrupt-IN
 * ring, device context, input context and report buffer.  Exactly one worker
 * thread ("usbhid") touches the rings after bring-up, so the event ring needs
 * no locking: commands, report polling and hotplug scans are all serialised on
 * that thread.  Events that complete while a command is in flight (e.g. a
 * queued keyboard report during mouse enumeration) are dispatched instead of
 * being dropped, and the eight deep interrupt-IN queue is re-armed per device.
 *
 * On any failure the driver keeps the legacy port/slot probe output and
 * returns success so the boot path is never blocked.
 */
#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>
#include <freax/time.h>
#include <freax/pci.h>
#include <freax/mm.h>
#include <freax/sched.h>
#include <freax/keyboard.h>
#include <freax/usbmouse.h>
#include <freax/blkdev.h>
#include <freax/netdev.h>
#include <freax/net.h>
#include <freax/bluetooth.h>
#include <freax/fs.h>
#include <freax/vfs.h>
#include <freax/spinlock.h>
#include <asm/pgtable.h>
#include <asm/cpu.h>
#include <asm/boot.h>

#define XHCI_CLASS 0x0c
#define XHCI_SUBCLASS 0x03
#define XHCI_PROGIF 0x30

/* Capability registers */
#define XHCI_CAPLEN 0x00
#define XHCI_HCSPARAMS1 0x04
#define XHCI_HCCPARAMS1 0x10
#define XHCI_DBOFF 0x14
#define XHCI_RTSOFF 0x18

/* Operational registers (relative to caplen) */
#define XHCI_USBCMD 0x00
#define XHCI_USBSTS 0x04
#define XHCI_CRCR 0x18
#define XHCI_DCBAAP 0x30
#define XHCI_CONFIG 0x38
#define XHCI_PORTS 0x400

/* Runtime registers (relative to rtsoff), interrupter 0 */
#define XHCI_ERSTSZ 0x28
#define XHCI_ERSTBA 0x30
#define XHCI_ERDP 0x38

#define XHCI_CMD_RUN 0x00000001u
#define XHCI_CMD_RESET 0x00000002u
#define XHCI_STS_HALT 0x00000001u
#define XHCI_STS_CNR 0x00000800u

/* PORTSC bits */
#define XHCI_PORT_CCS 0x00000001u
#define XHCI_PORT_PED 0x00000002u
#define XHCI_PORT_PR 0x00000010u
#define XHCI_PORT_PP 0x00000200u
#define XHCI_PORT_CSC 0x00020000u
#define XHCI_PORT_PEC 0x00040000u
#define XHCI_PORT_WRC 0x00080000u
#define XHCI_PORT_OCC 0x00100000u
#define XHCI_PORT_PRC 0x00200000u
#define XHCI_PORT_PLC 0x00400000u
#define XHCI_PORT_CEC 0x00800000u

/* Change bits are RW1C; never include PED (RW1CS would disable the port). */
#define XHCI_PORT_CHANGES                                                  \
    (XHCI_PORT_CSC | XHCI_PORT_PEC | XHCI_PORT_WRC | XHCI_PORT_OCC |       \
     XHCI_PORT_PRC | XHCI_PORT_PLC | XHCI_PORT_CEC)

#define ERDP_EHB 0x00000008u

/* TRB types */
#define TRB_NORMAL 1
#define TRB_SETUP 2
#define TRB_DATA 3
#define TRB_STATUS 4
#define TRB_LINK 6
#define TRB_ENABLE_SLOT 9
#define TRB_DISABLE_SLOT 10
#define TRB_ADDRESS_DEVICE 11
#define TRB_CONFIGURE_ENDPOINT 12
#define TRB_EVALUATE_CONTEXT 13
#define TRB_TRANSFER_EVENT 32
#define TRB_CMD_COMPLETE 33
#define TRB_PORT_STATUS 34

/* Generic TRB flags (in d3) */
#define TRB_CYCLE 0x00000001u
#define TRB_TC 0x00000002u
#define TRB_BSR 0x00000200u
#define TRB_CHAIN 0x00000010u
#define TRB_IOC 0x00000020u
#define TRB_IDT 0x00000040u
#define TRB_DIR_IN 0x00010000u
#define TRB_TRT_SHIFT 16

/* Completion codes */
#define CC_SUCCESS 1
#define CC_SHORT_PACKET 13

/* Standard requests */
#define USB_REQ_GET_DESCRIPTOR 6
#define USB_REQ_SET_CONFIGURATION 9
#define USB_REQ_SET_INTERFACE 11
#define USB_REQ_SET_IDLE 10
#define USB_REQ_SET_PROTOCOL 11
#define USB_REQ_GET_STATUS 0
#define USB_REQ_CLEAR_FEATURE 1
#define USB_REQ_SET_FEATURE 3
#define USB_DESC_DEVICE 1
#define USB_DESC_CONFIG 2
#define USB_DESC_STRING 3
#define USB_DESC_INTERFACE 4
#define USB_DESC_ENDPOINT 5
#define USB_DESC_HUB 0x29

/* CDC-ECM class-level requests */
#define USB_CDC_SET_ETHERNET_PACKET_FILTER 0x43
#define USB_CDC_SEND_ENCAPSULATED_COMMAND 0x00
#define USB_CDC_GET_ENCAPSULATED_RESPONSE 0x01
#define USB_CDC_PACKET_TYPE_DIRECTED 0x0004
#define USB_CDC_PACKET_TYPE_BROADCAST 0x0008
#define USB_CDC_PACKET_TYPE_ALL_MULTICAST 0x0002

/* RNDIS control protocol */
#define RNDIS_INITIALIZE_MSG 2
#define RNDIS_INITIALIZE_CMPLT 0x80000002u
#define RNDIS_QUERY_MSG 4
#define RNDIS_QUERY_CMPLT 0x80000004u
#define RNDIS_SET_MSG 5
#define RNDIS_SET_CMPLT 0x80000005u
#define RNDIS_PACKET_MSG 1
#define RNDIS_STATUS_SUCCESS 0
#define RNDIS_OID_CURRENT_PACKET_FILTER 0x0001010eu
#define RNDIS_OID_802_3_PERMANENT_ADDRESS 0x01010101u

#define USB_CLASS_HUB 9
#define USB_HUB_FEATURE_C_HUB_LOCAL_POWER 0
#define USB_HUB_FEATURE_C_HUB_OVER_CURRENT 1
#define USB_HUB_FEATURE_PORT_CONNECTION 0
#define USB_HUB_FEATURE_PORT_ENABLE 1
#define USB_HUB_FEATURE_PORT_RESET 4
#define USB_HUB_FEATURE_PORT_POWER 8
#define USB_HUB_FEATURE_C_PORT_CONNECTION 16
#define USB_HUB_FEATURE_C_PORT_ENABLE 17
#define USB_HUB_FEATURE_C_PORT_SUSPEND 18
#define USB_HUB_FEATURE_C_PORT_OVER_CURRENT 19
#define USB_HUB_FEATURE_C_PORT_RESET 20

#define USB_HUB_PORT_CONNECTION 0x0001
#define USB_HUB_PORT_ENABLE 0x0002
#define USB_HUB_PORT_OVER_CURRENT 0x0008
#define USB_HUB_PORT_RESET 0x0010
#define USB_HUB_PORT_POWER 0x0100
#define USB_HUB_PORT_LOW_SPEED 0x0200
#define USB_HUB_PORT_HIGH_SPEED 0x0400
#define USB_HUB_CHANGE_CONNECTION 0x0001
#define USB_HUB_CHANGE_RESET 0x0010

/* Endpoint types in endpoint contexts */
#define EP_TYPE_CONTROL 4
#define EP_TYPE_BULK_OUT 2
#define EP_TYPE_BULK_IN 6
#define EP_TYPE_INT_IN 7


/* Keep several interrupt-IN transfers in flight per device.  QEMU delivers a
 * queued HID report to whichever transfer is pending, and re-arming only after
 * the event is processed would lose the report generated while no transfer was
 * posted. */
#define HID_BUFS 32
#define HID_BUF_SIZE 8

/* CDC-ECM USB network adapter: one bulk-IN transfer is kept posted at a time;
 * completed frames wait in a small queue for the net poller to hand to
 * eth_input(). */
#define USB_NET_RX_MAX  NET_MAX_FRAME
#define USB_NET_RX_QLEN 8
/* RNDIS prepends a 44-byte packet header to each Ethernet frame. */
#define RNDIS_HDR_LEN 44
#define USB_NET_RX_MAX_RNDIS (RNDIS_HDR_LEN + NET_MAX_FRAME)

/* Bluetooth HCI event transport */
#define BT_EVT_MAX 260
#define BT_OP_RESET 0x0c03
#define BT_OP_SET_EVENT_MASK 0x0c01
#define BT_OP_INQUIRY 0x0401
#define BT_OP_READ_BD_ADDR 0x1009
#define BT_OP_READ_BUFFER_SIZE 0x1005
#define BT_OP_READ_LOCAL_VERSION 0x1001

#define XHCI_MAX_DEV 8
#define XHCI_MAX_PORTS 32
#define XHCI_HUB_PORTS 8

/* Mouse event record queue.  Kept small and bounded: the worker thread reports
 * every HID report to the log, and the poll API is an optional consumer. */
#define MOUSE_QDEPTH 32

enum xhci_hid_kind {
    HID_KIND_NONE = 0,
    HID_KIND_KEYBOARD = 1,
    HID_KIND_MOUSE = 2,
    HID_KIND_STORAGE = 3,
    HID_KIND_HUB = 4,
    HID_KIND_ECM = 5,
    HID_KIND_RNDIS = 6,
    HID_KIND_BT = 7,
};

struct xhci_trb {
    u32 d0;
    u32 d1;
    u32 d2;
    u32 d3;
};

struct xhci_ring {
    struct xhci_trb *trbs;
    u64 phys;
    u32 ntrbs;
    u32 enq;
    u32 cycle;
    const char *name;
};

struct xhci_dev {
    bool used;          /* slot allocated and owned by this entry */
    bool ready;         /* interrupt-IN endpoint configured */
    bool recover;       /* transfer failed, slot must be reset/disabled */
    u8 kind;
    u32 slot;
    u32 port;           /* root port this device is routed through */
    u32 route;          /* xHCI route string (hub port path) */
    u32 parent_slot;    /* hub slot, 0 for a root-port device */
    u32 hub_port;       /* downstream port on the parent hub */
    u32 speed;
    u32 ep0_mps;
    bool is_hub;
    u8 hub_nports;
    u16 hub_conn;
    u32 config_value;
    u32 iface;
    u32 ep_in_dci;
    u32 ep_in_mps;
    u32 ep_in_interval;
    u32 ep_in_outstanding;
    u32 ep_out_dci;
    u32 ep_out_mps;
    u32 bot_tag;
    bool storage_ready;
    struct xhci_ring ep0;
    struct xhci_ring epin;
    struct xhci_ring epout;
    u8 *bot_buf;
    u64 bot_buf_phys;
    struct blkdev blk;
    u8 *devctx;
    u64 devctx_phys;
    u8 *report;
    u64 report_phys;
    u8 last_keys[6];
    u32 last_seen[6];
    u8 last_mods;
    u32 hid_buf_next;
    /* CDC-ECM network state */
    u32 ctrl_iface;
    u32 ecm_alt;
    u32 ecm_mtu;
    u8 ecm_mac_str;
    bool ecm_ready;
    struct netdev net;
    u8 *rx_page[USB_NET_RX_QLEN];
    u64 rx_page_phys[USB_NET_RX_QLEN];
    u32 rx_head;
    u32 rx_tail;
    u32 rx_len[USB_NET_RX_QLEN];
    bool rx_pending;
    u8 *rx_copy;
    u64 rx_copy_phys;
    u8 *tx_buf;
    u64 tx_buf_phys;
    u32 rx_dropped;
    /* Bluetooth HCI */
    bool bt_ready;
    bool bt_pending;
    u16 bt_acl_mtu;
    u8 bt_addr[6];
    /* mouse accumulators and report counter */
    u32 reports;
    u32 buttons;
    s32 mx;
    s32 my;
    s32 wheel;
};

static volatile u8 *xhci_mmio;
static u32 xhci_op;
static u32 xhci_rt;
static u32 xhci_db;
static u32 xhci_ports;
static u32 xhci_slots;
static bool xhci_ready;
static bool xhci_started;

static struct xhci_ring cmd_ring;
static struct xhci_ring evt_ring;
static struct xhci_dev xhci_devs[XHCI_MAX_DEV];
static struct spinlock xhci_io_lock = SPINLOCK_INITIALIZER("xhci-io");

static u8 *erst;
static u64 erst_phys;
static u8 *dcbaap;
static u64 dcbaap_phys;
static u8 *inctx;
static u64 inctx_phys;
static u8 *ctrl_buf;
static u64 ctrl_buf_phys;
static u32 xhci_route_ctx;

/* Hotplug bookkeeping, indexed by 1-based port number. */
static u8 port_retry[XHCI_MAX_PORTS + 1];
static u8 port_fails[XHCI_MAX_PORTS + 1];

/* Mouse report queue (struct usbmouse_report). */
static struct usbmouse_report mouse_q[MOUSE_QDEPTH];
static u32 mouse_q_head;
static u32 mouse_q_tail;
static u32 mouse_seq;
static u32 mouse_dropped;

static inline u32 xhci_rd(u32 off)
{
    return *(volatile u32 *)(xhci_mmio + off);
}

static inline void xhci_wr(u32 off, u32 value)
{
    *(volatile u32 *)(xhci_mmio + off) = value;
}

static inline u64 xhci_rd64(u32 off)
{
    u64 lo = xhci_rd(off);

    return lo | ((u64)xhci_rd(off + 4) << 32);
}

static inline void xhci_wr64(u32 off, u64 value)
{
    xhci_wr(off, (u32)value);
    xhci_wr(off + 4, (u32)(value >> 32));
}

static inline void cpu_mfence(void)
{
    __asm__ volatile("mfence" ::: "memory");
}

static void xhci_spin(u32 iters)
{
    for (u32 i = 0; i < iters; i++)
        __asm__ volatile("pause");
}

static const char *xhci_kind_name(u32 kind)
{
    if (kind == HID_KIND_KEYBOARD)
        return "keyboard";
    if (kind == HID_KIND_MOUSE)
        return "mouse";
    if (kind == HID_KIND_STORAGE)
        return "storage";
    if (kind == HID_KIND_HUB)
        return "hub";
    if (kind == HID_KIND_ECM)
        return "cdc-ecm";
    if (kind == HID_KIND_RNDIS)
        return "rndis";
    if (kind == HID_KIND_BT)
        return "bluetooth";
    return "none";
}

static bool xhci_dma_alloc(const char *what, u8 **va, u64 *pa)
{
    struct page *pg = alloc_zeroed_page(MIGRATE_UNMOVABLE);

    if (!pg) {
        pr_err("xhci: %s: page allocation failed\n", what);
        return false;
    }
    *va = page_address(pg);
    if (!*va) {
        pr_err("xhci: %s: no direct-map address\n", what);
        return false;
    }
    memset(*va, 0, PAGE_SIZE);
    *pa = __pa(*va);
    if (!*pa || (*pa & 0x3f)) {
        pr_err("xhci: %s: bad phys %lx\n", what, (unsigned long)*pa);
        return false;
    }
    return true;
}

static bool xhci_ring_init(struct xhci_ring *ring, const char *name, u32 ntrbs)
{
    u8 *va;
    u64 pa;

    if (!xhci_dma_alloc(name, &va, &pa))
        return false;
    ring->trbs = (struct xhci_trb *)va;
    ring->phys = pa;
    ring->ntrbs = ntrbs;
    ring->enq = 0;
    ring->cycle = 1;
    ring->name = name;
    return true;
}

/*
 * Append one TRB and return its index.  The last slot of every ring holds a
 * Link TRB that points back at the ring base; wrapping toggles the producer
 * cycle state.
 */
static u32 xhci_ring_put(struct xhci_ring *ring, u32 d0, u32 d1, u32 d2,
                         u32 type, u32 flags)
{
    u32 idx = ring->enq;
    struct xhci_trb *t;

    if (idx >= ring->ntrbs - 1) {
        struct xhci_trb *link = &ring->trbs[ring->ntrbs - 1];

        link->d0 = (u32)ring->phys;
        link->d1 = (u32)(ring->phys >> 32);
        link->d2 = 0;
        link->d3 = (TRB_LINK << 10) | TRB_TC | ring->cycle;
        ring->enq = 0;
        ring->cycle ^= 1;
        idx = 0;
    }
    t = &ring->trbs[idx];
    t->d0 = d0;
    t->d1 = d1;
    t->d2 = d2;
    t->d3 = (type << 10) | flags | ring->cycle;
    cpu_mfence();
    ring->enq = idx + 1;
    return idx;
}

static void xhci_event_advance(void)
{
    evt_ring.enq++;
    if (evt_ring.enq >= evt_ring.ntrbs) {
        evt_ring.enq = 0;
        evt_ring.cycle ^= 1;
    }
    cpu_mfence();
    /* ERDP: next dequeue pointer, EHB is RW1C so write 1 to clear it. */
    xhci_wr64(xhci_rt + XHCI_ERDP,
              (evt_ring.phys + (u64)evt_ring.enq * 16) | ERDP_EHB);
}

static bool xhci_event_pop(struct xhci_trb *out)
{
    struct xhci_trb *t = &evt_ring.trbs[evt_ring.enq];
    u32 d3 = t->d3;

    if ((d3 & TRB_CYCLE) != evt_ring.cycle)
        return false;
    out->d0 = t->d0;
    out->d1 = t->d1;
    out->d2 = t->d2;
    out->d3 = d3;
    xhci_event_advance();
    return true;
}

static void xhci_doorbell(u32 slot, u32 value)
{
    cpu_mfence();
    xhci_wr(xhci_db + slot * 4, value);
}

static struct xhci_dev *xhci_dev_by_slot(u32 slot)
{
    for (u32 i = 0; i < XHCI_MAX_DEV; i++) {
        if (xhci_devs[i].used && xhci_devs[i].slot == slot)
            return &xhci_devs[i];
    }
    return NULL;
}

static struct xhci_dev *xhci_dev_by_port(u32 port)
{
    for (u32 i = 0; i < XHCI_MAX_DEV; i++) {
        if (xhci_devs[i].used && xhci_devs[i].port == port)
            return &xhci_devs[i];
    }
    return NULL;
}

static struct xhci_dev *xhci_dev_alloc(void)
{
    for (u32 i = 0; i < XHCI_MAX_DEV; i++) {
        if (!xhci_devs[i].used)
            return &xhci_devs[i];
    }
    return NULL;
}

/* Forward declarations for the event dispatcher. */
static void xhci_hid_event(const struct xhci_trb *e);
static void xhci_port_event(const struct xhci_trb *e);
static void xhci_hid_submit(struct xhci_dev *d, u32 buf);
static void xhci_hid_arm_all(struct xhci_dev *d);
static bool xhci_net_event(const struct xhci_trb *e);
static bool xhci_bt_event(const struct xhci_trb *e);

/*
 * Dispatch an event that is not the command completion we are waiting for.
 * Called from the command wait loops so reports arriving during enumeration
 * are not lost.
 */
static void xhci_async_event(const struct xhci_trb *e)
{
    u32 type = (e->d3 >> 10) & 0x3f;

    if (type == TRB_TRANSFER_EVENT) {
        if (!xhci_net_event(e) && !xhci_bt_event(e))
            xhci_hid_event(e);
    } else if (type == TRB_PORT_STATUS)
        xhci_port_event(e);
}

/*
 * Queue a command TRB and wait for its command completion event.
 * Returns the completion code (CC_SUCCESS on success), -1 on timeout.
 */
static int xhci_cmd_submit(const char *what, u32 d0, u32 d1, u32 d2,
                           u32 type, u32 flags, u32 *slot_out)
{
    u32 idx = xhci_ring_put(&cmd_ring, d0, d1, d2, type, flags);
    u64 tphys = cmd_ring.phys + (u64)idx * 16;

    xhci_doorbell(0, 0);
    for (u32 i = 0; i < 200000; i++) {
        struct xhci_trb e;
        u32 etype;

        if (!xhci_event_pop(&e)) {
            xhci_spin(50);
            continue;
        }
        etype = (e.d3 >> 10) & 0x3f;
        if (etype != TRB_CMD_COMPLETE) {
            xhci_async_event(&e);
            continue;
        }
        u32 slot = (e.d3 >> 24) & 0xff;
        u64 ptr = (u64)e.d0 | ((u64)e.d1 << 32);

        if (slot_out)
            *slot_out = slot;
        if (ptr != tphys)
            pr_warn("xhci: %s event trb=%lx (expected %lx)\n", what,
                    (unsigned long)ptr, (unsigned long)tphys);
        return (int)((e.d2 >> 24) & 0xff);
    }
    pr_err("xhci: %s command timeout\n", what);
    return -1;
}

static int xhci_xfer_wait(struct xhci_dev *d, u32 dci, u32 *residual)
{
    for (u32 i = 0; i < 200000; i++) {
        struct xhci_trb e;
        u32 etype;

        if (!xhci_event_pop(&e)) {
            xhci_spin(50);
            continue;
        }
        etype = (e.d3 >> 10) & 0x3f;
        if (etype != TRB_TRANSFER_EVENT) {
            xhci_async_event(&e);
            continue;
        }
        u32 slot = (e.d3 >> 24) & 0xff;
        u32 ep = (e.d3 >> 16) & 0x1f;

        if (!d->used || slot != d->slot || ep != dci) {
            xhci_async_event(&e);
            continue;
        }
        if (residual)
            *residual = e.d2 & 0xffffff;
        return (int)((e.d2 >> 24) & 0xff);
    }
    pr_err("xhci: transfer on slot %u dci %u timed out\n", d->slot, dci);
    return -1;
}

static u32 be32(const u8 *p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

static u32 le32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static void put_le32(u8 *p, u32 v)
{
    p[0] = v & 0xff;
    p[1] = (v >> 8) & 0xff;
    p[2] = (v >> 16) & 0xff;
    p[3] = (v >> 24) & 0xff;
}

static void put_be32(u8 *p, u32 v)
{
    p[0] = (v >> 24) & 0xff;
    p[1] = (v >> 16) & 0xff;
    p[2] = (v >> 8) & 0xff;
    p[3] = v & 0xff;
}

static int xhci_bulk(struct xhci_dev *d, u32 dci, void *buf, u32 len,
                     u32 *residual)
{
    struct xhci_ring *ring;
    u64 p;
    u32 idx;
    int cc;

    if (!d->used || !dci || !len)
        return -1;
    ring = (dci == d->ep_in_dci) ? &d->epin : &d->epout;
    p = __pa(buf);
    idx = xhci_ring_put(ring, (u32)p, (u32)(p >> 32), len, TRB_NORMAL,
                        TRB_IOC);
    (void)idx;
    xhci_doorbell(d->slot, dci);
    cc = xhci_xfer_wait(d, dci, residual);
    return (cc == CC_SUCCESS || cc == CC_SHORT_PACKET) ? 0 : -1;
}

/* Send a zero-length packet on the bulk-OUT endpoint.  CDC-ECM receivers use
 * packet boundaries to delimit frames, so a frame whose size is a multiple of
 * the endpoint packet size needs an explicit short packet. */
static int xhci_bulk_zlp(struct xhci_dev *d)
{
    u32 dci = d->ep_out_dci;
    int cc;

    if (!d->used || !dci)
        return -1;
    xhci_ring_put(&d->epout, 0, 0, 0, TRB_NORMAL, TRB_IOC);
    xhci_doorbell(d->slot, dci);
    cc = xhci_xfer_wait(d, dci, NULL);
    return (cc == CC_SUCCESS || cc == CC_SHORT_PACKET) ? 0 : -1;
}

static int xhci_bot(struct xhci_dev *d, const u8 *cdb, u32 cdb_len, u32 len,
                    bool data_in)
{
    u8 *cbw = d->bot_buf;
    u8 *csw = d->bot_buf + 64;
    u32 tag = ++d->bot_tag;

    memset(cbw, 0, 31);
    cbw[0] = 0x55;
    cbw[1] = 0x53;
    cbw[2] = 0x42;
    cbw[3] = 0x43;
    put_le32(cbw + 4, tag);
    put_le32(cbw + 8, len);
    cbw[12] = data_in ? 0x80 : 0x00;
    cbw[13] = 0;
    cbw[14] = (u8)cdb_len;
    memcpy(cbw + 15, cdb, cdb_len);
    if (xhci_bulk(d, d->ep_out_dci, cbw, 31, NULL) != 0) {
        pr_err("xhci: bot cbw failed slot=%u\n", d->slot);
        return -1;
    }
    if (len) {
        u32 dci = data_in ? d->ep_in_dci : d->ep_out_dci;
        if (xhci_bulk(d, dci, d->report, len, NULL) != 0) {
            pr_err("xhci: bot data failed slot=%u len=%u in=%u\n",
                   d->slot, len, data_in);
            return -1;
        }
    }
    memset(csw, 0, 13);
    if (xhci_bulk(d, d->ep_in_dci, csw, 13, NULL) != 0) {
        pr_err("xhci: bot csw failed slot=%u\n", d->slot);
        return -1;
    }
    if (csw[0] != 0x55 || csw[1] != 0x53 || csw[2] != 0x42 ||
        csw[3] != 0x53) {
        pr_err("xhci: bot bad csw sig slot=%u\n", d->slot);
        return -1;
    }
    if (le32(csw + 4) != tag || csw[12] != 0) {
        pr_err("xhci: bot csw tag=%x want=%x status=%u\n", le32(csw + 4),
               tag, csw[12]);
        return -1;
    }
    return 0;
}

static int usb_blk_read(struct blkdev *dev, u64 lba, u32 count, void *buf)
{
    struct xhci_dev *d = dev->private;
    u8 *dst = buf;
    u64 flags;

    if (!d || !d->storage_ready)
        return -1;
    flags = spin_lock_irqsave(&xhci_io_lock);
    while (count) {
        u32 n = count > 8 ? 8 : count;
        u8 cdb[10];

        memset(cdb, 0, sizeof(cdb));
        cdb[0] = 0x28;
        put_be32(cdb + 2, (u32)lba);
        cdb[7] = (n >> 8) & 0xff;
        cdb[8] = n & 0xff;
        if (xhci_bot(d, cdb, 10, n * BLKDEV_SECTOR, true) != 0) {
            spin_unlock_irqrestore(&xhci_io_lock, flags);
            return -1;
        }
        memcpy(dst, d->report, n * BLKDEV_SECTOR);
        dst += n * BLKDEV_SECTOR;
        lba += n;
        count -= n;
    }
    spin_unlock_irqrestore(&xhci_io_lock, flags);
    return 0;
}

static int usb_blk_write(struct blkdev *dev, u64 lba, u32 count,
                         const void *buf)
{
    struct xhci_dev *d = dev->private;
    const u8 *src = buf;
    u64 flags;

    if (!d || !d->storage_ready)
        return -1;
    flags = spin_lock_irqsave(&xhci_io_lock);
    while (count) {
        u32 n = count > 8 ? 8 : count;
        u8 cdb[10];

        memcpy(d->report, src, n * BLKDEV_SECTOR);
        memset(cdb, 0, sizeof(cdb));
        cdb[0] = 0x2a;
        put_be32(cdb + 2, (u32)lba);
        cdb[7] = (n >> 8) & 0xff;
        cdb[8] = n & 0xff;
        if (xhci_bot(d, cdb, 10, n * BLKDEV_SECTOR, false) != 0) {
            spin_unlock_irqrestore(&xhci_io_lock, flags);
            return -1;
        }
        src += n * BLKDEV_SECTOR;
        lba += n;
        count -= n;
    }
    spin_unlock_irqrestore(&xhci_io_lock, flags);
    return 0;
}

static u64 usb_blk_capacity(struct blkdev *dev)
{
    return dev->sectors;
}

static const struct blkdev_ops usb_blk_ops = {
    .read = usb_blk_read,
    .write = usb_blk_write,
    .capacity = usb_blk_capacity,
};

static int xhci_storage_init(struct xhci_dev *d)
{
    u8 cdb[10];
    u32 last;
    u32 bsize;
    char name[BLKDEV_NAME_LEN];

    memset(cdb, 0, sizeof(cdb));
    (void)xhci_bot(d, cdb, 6, 0, false);
    cdb[0] = 0x25;
    if (xhci_bot(d, cdb, 10, 8, true) != 0)
        return -1;
    last = be32(d->report);
    bsize = be32(d->report + 4);
    if (bsize != BLKDEV_SECTOR || last == 0)
        return -1;
    memset(&d->blk, 0, sizeof(d->blk));
    snprintf(name, sizeof(name), "usb%u", d->slot);
    memcpy(d->blk.name, name, sizeof(name));
    d->blk.ops = &usb_blk_ops;
    d->blk.sectors = (u64)last + 1;
    d->blk.private = d;
    d->storage_ready = true;
    blkdev_register(&d->blk);
    pr_info("xhci: usb-storage ready slot=%u sectors=%lu block=%u\n",
            d->slot, (unsigned long)d->blk.sectors, bsize);
    if (usb_blk_read(&d->blk, 0, 1, d->report) == 0)
        pr_info("xhci: usb-storage read sector0 ok %02x %02x %02x %02x\n",
                d->report[0], d->report[1], d->report[2], d->report[3]);
    else
        pr_err("xhci: usb-storage read sector0 failed slot=%u\n", d->slot);
    {
        u64 last = d->blk.sectors - 1;
        u8 save[BLKDEV_SECTOR];
        u8 pat[BLKDEV_SECTOR];

        memset(pat, 0xa5, sizeof(pat));
        if (usb_blk_read(&d->blk, last, 1, save) == 0 &&
            usb_blk_write(&d->blk, last, 1, pat) == 0 &&
            usb_blk_read(&d->blk, last, 1, pat) == 0 &&
            pat[0] == 0xa5 && pat[511] == 0xa5 &&
            usb_blk_write(&d->blk, last, 1, save) == 0)
            pr_info("xhci: usb-storage write/readback ok sector=%lu\n",
                    (unsigned long)last);
        else
            pr_err("xhci: usb-storage write/readback failed slot=%u\n",
                   d->slot);
    }
    return 0;
}

static int xhci_control(struct xhci_dev *d, u8 reqtype, u8 request, u16 value,
                        u16 index, u16 length, void *buf)
{
    u64 dphys = __pa(buf);
    u32 trt = 0;
    u32 status_dir;

    if (!d->used)
        return -1;
    if (length && (reqtype & 0x80))
        trt = 3; /* IN data stage */
    else if (length)
        trt = 2; /* OUT data stage */

    xhci_ring_put(&d->ep0, (u32)reqtype | ((u32)request << 8) |
                  ((u32)value << 16),
                  (u32)index | ((u32)length << 16), 8, TRB_SETUP,
                  TRB_IDT | TRB_CHAIN | (trt << TRB_TRT_SHIFT));
    if (length) {
        u64 p = dphys;

        xhci_ring_put(&d->ep0, (u32)p, (u32)(p >> 32), length, TRB_DATA,
                      TRB_CHAIN | ((reqtype & 0x80) ? TRB_DIR_IN : 0));
        status_dir = 0; /* OUT status after IN data */
    } else {
        status_dir = TRB_DIR_IN;
    }
    xhci_ring_put(&d->ep0, 0, 0, 0, TRB_STATUS, TRB_IOC | status_dir);
    xhci_doorbell(d->slot, 1);
    return xhci_xfer_wait(d, 1, NULL);
}

static void xhci_ctx_slot(u8 *base, u32 speed, u32 port, u32 entries)
{
    u32 *c = (u32 *)base;

    c[0] = (xhci_route_ctx & 0xfffffu) | (speed << 20) | (entries << 27);
    c[1] = (port & 0xffu) << 16;
    c[2] = 0;
    c[3] = 0;
}

static void xhci_ctx_ep(u8 *base, u32 dci, u32 mps, u32 type, u64 deq,
                        u32 interval)
{
    u32 *c = (u32 *)(base + 32 * dci);

    c[0] = (interval & 0xff) << 16;
    c[1] = (3u << 1) | (type << 3) | (mps << 16);
    c[2] = (u32)((deq & ~0xfull) | 1u); /* DCS = 1 */
    c[3] = (u32)(deq >> 32);
    c[4] = 8; /* average TRB length */
    c[5] = 0;
    c[6] = 0;
    c[7] = 0;
}

/*
 * Build an input context.  add_flags bit 0 selects the slot context and bit n
 * selects endpoint DCI n.  A0=1/A1=0 declares a single configuration/alt.
 * The shared inctx page is only used while a command is being submitted, and
 * all command submission is serialised on the usbhid thread.
 */
static void xhci_input_ctx(u32 add_flags, u32 drop_flags, u32 cfg, u32 iface,
                           u32 entries, u32 speed, u32 port, u32 ep0_mps,
                           u64 ep0_deq, u32 add_dci, u32 ep_type, u32 ep_mps,
                           u32 ep_interval, u64 ep_deq, u32 a0)
{
    u32 *icc = (u32 *)inctx;

    memset(inctx, 0, PAGE_SIZE);
    icc[0] = drop_flags;
    icc[1] = add_flags;
    icc[6] = cfg | (iface << 8) | (a0 ? (1u << 31) : 0);
    icc[7] = 0;
    xhci_ctx_slot(inctx + 32, speed, port, entries);
    if (add_flags & (1u << 1))
        xhci_ctx_ep(inctx + 32, 1, ep0_mps, EP_TYPE_CONTROL, ep0_deq, 0);
    if (add_dci && (add_flags & (1u << add_dci)))
        xhci_ctx_ep(inctx + 32, add_dci, ep_mps, ep_type, ep_deq, ep_interval);
}

/*
 * CDC-ECM USB network adapter.
 *
 * The host posts one bulk-IN transfer at a time and copies completed frames
 * into a small queue; the generic net poller drains that queue and hands the
 * frames to eth_input() outside the xHCI lock (so an ARP reply can transmit
 * without deadlocking).  Transmits are synchronous bulk-OUT transfers.  All
 * ring access is serialised by xhci_io_lock, which the usbhid worker already
 * holds while polling events.
 */
static void xhci_net_rx_submit(struct xhci_dev *d)
{
    u64 p;
    u32 want;

    if (!d->ecm_ready || d->rx_pending)
        return;
    want = d->kind == HID_KIND_RNDIS ? USB_NET_RX_MAX_RNDIS : USB_NET_RX_MAX;
    p = d->report_phys;
    xhci_ring_put(&d->epin, (u32)p, (u32)(p >> 32), want, TRB_NORMAL,
                  TRB_IOC);
    xhci_doorbell(d->slot, d->ep_in_dci);
    d->rx_pending = true;
}

static bool xhci_net_event(const struct xhci_trb *e)
{
    u32 slot = (e->d3 >> 24) & 0xff;
    u32 dci = (e->d3 >> 16) & 0x1f;
    u32 code = (e->d2 >> 24) & 0xff;
    u32 residual = e->d2 & 0xffffff;
    struct xhci_dev *d = xhci_dev_by_slot(slot);

    if (!d || !d->ecm_ready || dci != d->ep_in_dci)
        return false;
    d->rx_pending = false;
    if (code == CC_SUCCESS || code == CC_SHORT_PACKET) {
        u32 total = d->kind == HID_KIND_RNDIS ? USB_NET_RX_MAX_RNDIS :
            USB_NET_RX_MAX;
        u32 got = residual < total ? total - residual : 0;
        u32 len = got;
        u8 *src = d->report;
        u32 next = (d->rx_head + 1) % USB_NET_RX_QLEN;

        if (d->kind == HID_KIND_RNDIS) {
            u32 type = le32(d->report);
            u32 doff = 8 + le32(d->report + 8);
            u32 dlen = le32(d->report + 12);

            if (type == RNDIS_PACKET_MSG && got >= RNDIS_HDR_LEN &&
                doff >= RNDIS_HDR_LEN && doff + dlen <= got) {
                len = dlen;
                src = d->report + doff;
            } else {
                len = 0;
            }
        }
        if (len >= NET_ETH_HLEN && len <= NET_MAX_FRAME &&
            next != d->rx_tail) {
            memcpy(d->rx_page[d->rx_head], src, len);
            d->rx_len[d->rx_head] = len;
            d->rx_head = next;
        } else {
            d->net.rx_dropped++;
        }
    } else {
        pr_err("xhci: usb-net rx failed slot=%u code=%u\n", slot, code);
        d->net.rx_dropped++;
    }
    xhci_net_rx_submit(d);
    return true;
}

static int xhci_net_send(struct netdev *dev, const void *frame, usize len)
{
    struct xhci_dev *d = dev->private;
    u64 flags;
    int ret;

    if (!d || !d->ecm_ready || !d->ep_out_dci)
        return -ENODEV;
    if (d->kind == HID_KIND_RNDIS) {
        u8 *hdr = d->tx_buf;
        u32 total = (u32)len + RNDIS_HDR_LEN;

        if (!hdr || total > PAGE_SIZE)
            return -EMSGSIZE;
        memset(hdr, 0, RNDIS_HDR_LEN);
        put_le32(hdr + 0, RNDIS_PACKET_MSG);
        put_le32(hdr + 4, total);
        put_le32(hdr + 8, RNDIS_HDR_LEN - 8);
        put_le32(hdr + 12, (u32)len);
        memcpy(hdr + RNDIS_HDR_LEN, frame, len);
        flags = spin_lock_irqsave(&xhci_io_lock);
        ret = xhci_bulk(d, d->ep_out_dci, hdr, total, NULL);
        spin_unlock_irqrestore(&xhci_io_lock, flags);
        return ret == 0 ? 0 : -EIO;
    }
    flags = spin_lock_irqsave(&xhci_io_lock);
    ret = xhci_bulk(d, d->ep_out_dci, (void *)frame, (u32)len, NULL);
    if (ret == 0 && d->ep_out_mps && (len % d->ep_out_mps) == 0)
        ret = xhci_bulk_zlp(d);
    spin_unlock_irqrestore(&xhci_io_lock, flags);
    return ret == 0 ? 0 : -EIO;
}

static int xhci_net_poll(struct netdev *dev)
{
    struct xhci_dev *d = dev->private;
    u64 flags;
    int delivered = 0;

    if (!d || !d->ecm_ready)
        return 0;
    flags = spin_lock_irqsave(&xhci_io_lock);
    xhci_net_rx_submit(d);
    while (d->rx_tail != d->rx_head) {
        u32 len = d->rx_len[d->rx_tail];

        memcpy(d->rx_copy, d->rx_page[d->rx_tail], len);
        d->rx_tail = (d->rx_tail + 1) % USB_NET_RX_QLEN;
        spin_unlock_irqrestore(&xhci_io_lock, flags);
        dev->rx_packets++;
        eth_input(dev, d->rx_copy, len);
        delivered++;
        flags = spin_lock_irqsave(&xhci_io_lock);
        if (!d->ecm_ready) {
            spin_unlock_irqrestore(&xhci_io_lock, flags);
            break;
        }
    }
    spin_unlock_irqrestore(&xhci_io_lock, flags);
    return delivered;
}

static const struct netdev_ops xhci_net_ops = {
    .send = xhci_net_send,
    .poll = xhci_net_poll,
};

static int xhci_hexval(u8 c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/* The ECM functional descriptor points at a string holding the MAC address as
 * 12 hex digits ("400102030405" on QEMU).  Parse it into d->net.mac, keeping
 * the default when the device does not provide one. */
static void xhci_ecm_read_mac(struct xhci_dev *d)
{
    int cc;
    u32 i;
    u8 mac[6];
    u32 nibbles = 0;
    int hi = -1;

    if (!d->ecm_mac_str)
        return;
    memset(ctrl_buf, 0, 64);
    cc = xhci_control(d, 0x80, USB_REQ_GET_DESCRIPTOR,
                      0x0300 | d->ecm_mac_str, 0x0409, 64, ctrl_buf);
    if (cc != CC_SUCCESS && cc != CC_SHORT_PACKET)
        return;
    if (ctrl_buf[1] != USB_DESC_STRING)
        return;
    memset(mac, 0, sizeof(mac));
    for (i = 2; i + 1 < ctrl_buf[0] && i < 64; i += 2) {
        int v = xhci_hexval(ctrl_buf[i]);

        if (v < 0)
            break;
        if (hi < 0) {
            hi = v;
        } else {
            if (nibbles < 6)
                mac[nibbles] = (u8)((hi << 4) | v);
            nibbles++;
            hi = -1;
        }
    }
    if (nibbles >= 6 && (mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]))
        memcpy(d->net.mac, mac, 6);
}

static void usbnet_probe_thread(void *arg)
{
    struct xhci_dev *d = arg;
    struct net_dhcp_lease lease;
    int ret = -1;

    sched_sleep_ms(150);
    if (!d || !d->ecm_ready)
        return;
    for (u32 attempt = 0; attempt < 3 && d->ecm_ready; attempt++) {
        ret = net_dhcp_run(&lease, 4000);
        if (ret == 0)
            break;
        sched_sleep_ms(1000);
    }
    if (ret == 0)
        pr_info("net: usb dhcp %u.%u.%u.%u gw %u.%u.%u.%u dns %u.%u.%u.%u\n",
                (lease.ip >> 24) & 0xFF, (lease.ip >> 16) & 0xFF,
                (lease.ip >> 8) & 0xFF, lease.ip & 0xFF,
                (lease.gateway >> 24) & 0xFF, (lease.gateway >> 16) & 0xFF,
                (lease.gateway >> 8) & 0xFF, lease.gateway & 0xFF,
                (lease.dns >> 24) & 0xFF, (lease.dns >> 16) & 0xFF,
                (lease.dns >> 8) & 0xFF, lease.dns & 0xFF);
    else
        pr_info("net: usb dhcp timeout\n");
}

/*
 * Bring up a USB network adapter.  ECM is configured with SET_INTERFACE and
 * the CDC packet filter; RNDIS exchanges encapsulated control messages until
 * the device reports its data path initialized.  Both share the bulk
 * endpoints and the netdev poller.
 */
static int xhci_rndis_exchange(struct xhci_dev *d, u32 expect)
{
    int cc;

    for (u32 i = 0; i < 20; i++) {
        memset(ctrl_buf, 0, 256);
        cc = xhci_control(d, 0xa1, USB_CDC_GET_ENCAPSULATED_RESPONSE, 0, 0,
                          256, ctrl_buf);
        if ((cc == CC_SUCCESS || cc == CC_SHORT_PACKET) &&
            le32(ctrl_buf) == expect)
            return (int)le32(ctrl_buf + 12); /* status for cmplt types */
        sched_sleep_ms(5);
    }
    return -1;
}

static int xhci_rndis_handshake(struct xhci_dev *d)
{
    u8 *m = ctrl_buf;
    int cc;
    int status;

    memset(m, 0, 256);
    put_le32(m + 0, RNDIS_INITIALIZE_MSG);
    put_le32(m + 4, 24);
    put_le32(m + 8, 1);        /* RequestId */
    put_le32(m + 12, 1);       /* MajorVersion */
    put_le32(m + 16, 0);       /* MinorVersion */
    put_le32(m + 20, 0x4000);  /* MaxTransferSize */
    cc = xhci_control(d, 0x21, USB_CDC_SEND_ENCAPSULATED_COMMAND, 0, 0, 24,
                      m);
    pr_info("xhci: slot %u rndis initialize cc=%d\n", d->slot, cc);
    if (cc != CC_SUCCESS)
        return -1;
    status = xhci_rndis_exchange(d, RNDIS_INITIALIZE_CMPLT);
    pr_info("xhci: slot %u rndis initialize status=%d\n", d->slot, status);
    if (status != RNDIS_STATUS_SUCCESS)
        return -1;

    memset(m, 0, 256);
    put_le32(m + 0, RNDIS_SET_MSG);
    put_le32(m + 4, 32);
    put_le32(m + 8, 2);        /* RequestId */
    put_le32(m + 12, RNDIS_OID_CURRENT_PACKET_FILTER);
    put_le32(m + 16, 4);       /* InformationBufferLength */
    put_le32(m + 20, 20);      /* InformationBufferOffset */
    put_le32(m + 24, 0);       /* DeviceVcHandle */
    put_le32(m + 28, 0xffffffffu); /* directed|broadcast|multicast|promisc */
    cc = xhci_control(d, 0x21, USB_CDC_SEND_ENCAPSULATED_COMMAND, 0, 0, 32,
                      m);
    pr_info("xhci: slot %u rndis set-filter cc=%d\n", d->slot, cc);
    if (cc != CC_SUCCESS)
        return -1;
    status = xhci_rndis_exchange(d, RNDIS_SET_CMPLT);
    pr_info("xhci: slot %u rndis set-filter status=%d\n", d->slot, status);
    return status == RNDIS_STATUS_SUCCESS ? 0 : -1;
}

/* Ask the RNDIS device for its permanent 802.3 address (QEMU returns the
 * emulated NIC MAC, phones return their own). */
static void xhci_rndis_read_mac(struct xhci_dev *d, u8 *mac)
{
    u8 *m = ctrl_buf;
    int cc;
    int status;
    u32 ilen;
    u32 ioff;

    memset(m, 0, 256);
    put_le32(m + 0, RNDIS_QUERY_MSG);
    put_le32(m + 4, 28);
    put_le32(m + 8, 3);   /* RequestId */
    put_le32(m + 12, RNDIS_OID_802_3_PERMANENT_ADDRESS);
    put_le32(m + 16, 0);  /* InformationBufferLength */
    put_le32(m + 20, 0);  /* InformationBufferOffset */
    put_le32(m + 24, 0);  /* DeviceVcHandle */
    cc = xhci_control(d, 0x21, USB_CDC_SEND_ENCAPSULATED_COMMAND, 0, 0, 28,
                      m);
    if (cc != CC_SUCCESS)
        return;
    status = xhci_rndis_exchange(d, RNDIS_QUERY_CMPLT);
    if (status != RNDIS_STATUS_SUCCESS)
        return;
    ilen = le32(ctrl_buf + 16);
    ioff = le32(ctrl_buf + 20);
    if (ilen >= 6 && 8 + ioff + 6 <= 256) {
        memcpy(mac, ctrl_buf + 8 + ioff, 6);
        pr_info("xhci: slot %u rndis mac=%02x:%02x:%02x:%02x:%02x:%02x\n",
                d->slot, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    }
}

static int xhci_net_init(struct xhci_dev *d, u32 speed, u32 port, u32 *slot)
{
    u32 iface = d->iface | (d->ecm_alt << 8);
    u32 max_dci = d->ep_in_dci > d->ep_out_dci ?
        d->ep_in_dci : d->ep_out_dci;
    u8 rndis_mac[6];
    bool have_rndis_mac = false;
    int cc;
    u32 i;

    memset(rndis_mac, 0, sizeof(rndis_mac));

    if (d->kind == HID_KIND_ECM) {
        cc = xhci_control(d, 0x01, USB_REQ_SET_INTERFACE, (u16)d->ecm_alt,
                          (u16)d->iface, 0, ctrl_buf);
        pr_info("xhci: slot %u set-interface(%u alt %u) cc=%d\n", d->slot,
                d->iface, d->ecm_alt, cc);
        if (cc != CC_SUCCESS)
            return -1;
        cc = xhci_control(d, 0x21, USB_CDC_SET_ETHERNET_PACKET_FILTER,
                          USB_CDC_PACKET_TYPE_DIRECTED |
                          USB_CDC_PACKET_TYPE_BROADCAST |
                          USB_CDC_PACKET_TYPE_ALL_MULTICAST,
                          (u16)d->ctrl_iface, 0, ctrl_buf);
        pr_info("xhci: slot %u ecm packet filter cc=%d\n", d->slot, cc);
    } else {
        memset(ctrl_buf, 0, 256);
        cc = xhci_control(d, 0x01, USB_REQ_SET_INTERFACE, (u16)d->ecm_alt,
                          (u16)d->iface, 0, ctrl_buf);
        pr_info("xhci: slot %u set-interface(%u alt %u) cc=%d\n", d->slot,
                d->iface, d->ecm_alt, cc);
        if (xhci_rndis_handshake(d) != 0)
            return -1;
        xhci_rndis_read_mac(d, rndis_mac);
        have_rndis_mac = true;
    }

    for (i = 0; i < USB_NET_RX_QLEN; i++) {
        struct page *pg = alloc_zeroed_page(MIGRATE_UNMOVABLE);

        if (!pg)
            return -1;
        d->rx_page[i] = page_address(pg);
        if (!d->rx_page[i])
            return -1;
        d->rx_page_phys[i] = __pa(d->rx_page[i]);
    }
    {
        struct page *pg = alloc_zeroed_page(MIGRATE_UNMOVABLE);

        if (!pg)
            return -1;
        d->rx_copy = page_address(pg);
        if (!d->rx_copy)
            return -1;
        d->rx_copy_phys = __pa(d->rx_copy);
        pg = alloc_zeroed_page(MIGRATE_UNMOVABLE);
        if (!pg)
            return -1;
        d->tx_buf = page_address(pg);
        if (!d->tx_buf)
            return -1;
        d->tx_buf_phys = __pa(d->tx_buf);
    }
    d->rx_head = 0;
    d->rx_tail = 0;
    d->rx_pending = false;

    xhci_input_ctx((1u << 0) | (1u << d->ep_in_dci) |
                   (1u << d->ep_out_dci), 0, d->config_value, iface,
                   max_dci, speed, port, d->ep0_mps, d->ep0.phys,
                   d->ep_in_dci, EP_TYPE_BULK_IN, d->ep_in_mps, 1,
                   d->epin.phys, 1);
    xhci_ctx_ep(inctx + 32, d->ep_out_dci, d->ep_out_mps,
                EP_TYPE_BULK_OUT, d->epout.phys, 0);
    cc = xhci_cmd_submit("configure-net", (u32)inctx_phys,
                         (u32)(inctx_phys >> 32), 0,
                         TRB_CONFIGURE_ENDPOINT, d->slot << 24, slot);
    pr_info("xhci: slot %u configure-net cc=%u in=%u out=%u\n", d->slot, cc,
            d->ep_in_dci, d->ep_out_dci);
    if (cc != CC_SUCCESS)
        return -1;

    memset(&d->net, 0, sizeof(d->net));
    snprintf(d->net.name, sizeof(d->net.name), "usb%u", d->slot);
    d->net.mac[0] = 0x02;
    d->net.mac[1] = 0x00;
    d->net.mac[2] = 0x00;
    d->net.mac[3] = 0x00;
    d->net.mac[4] = 0x00;
    d->net.mac[5] = (u8)(d->slot & 0x7f);
    d->net.mtu = d->ecm_mtu ? d->ecm_mtu : NETDEV_MTU;
    d->net.ops = &xhci_net_ops;
    d->net.private = d;
    d->ecm_ready = true;
    if (d->kind == HID_KIND_ECM)
        xhci_ecm_read_mac(d);
    else if (have_rndis_mac &&
             (rndis_mac[0] | rndis_mac[1] | rndis_mac[2] | rndis_mac[3] |
              rndis_mac[4] | rndis_mac[5]))
        memcpy(d->net.mac, rndis_mac, 6);
    if (netdev_register(&d->net) != 0) {
        d->ecm_ready = false;
        return -1;
    }
    xhci_net_rx_submit(d);
    pr_info("xhci: usb-net %s ready slot=%u port=%u mac=%02x:%02x:%02x:%02x:"
            "%02x:%02x mtu=%u\n",
            d->kind == HID_KIND_RNDIS ? "RNDIS" : "ECM", d->slot, d->port,
            d->net.mac[0], d->net.mac[1], d->net.mac[2], d->net.mac[3],
            d->net.mac[4], d->net.mac[5], d->net.mtu);
    kthread_create("usbnet", usbnet_probe_thread, d);
    return 0;
}

/*
 * Bluetooth HCI transport: the interrupt-IN endpoint carries HCI events.
 * Commands are class control requests; their Command Complete/Status events
 * are collected synchronously during bring-up, while inquiry results are
 * processed asynchronously by the usbhid worker.
 */
static void xhci_bt_arm(struct xhci_dev *d)
{
    u64 p;

    if (!d->bt_ready || d->bt_pending)
        return;
    p = d->report_phys;
    xhci_ring_put(&d->epin, (u32)p, (u32)(p >> 32), BT_EVT_MAX, TRB_NORMAL,
                  TRB_IOC);
    xhci_doorbell(d->slot, d->ep_in_dci);
    d->bt_pending = true;
}

/* Wait up to timeout_ms for one event packet on the interrupt-IN endpoint. */
static int xhci_bt_wait(struct xhci_dev *d, u32 timeout_ms)
{
    u64 deadline = time_uptime_ms() + timeout_ms;

    xhci_bt_arm(d);
    while (time_uptime_ms() < deadline) {
        struct xhci_trb e;

        if (!xhci_event_pop(&e)) {
            xhci_spin(100);
            continue;
        }
        if (((e.d3 >> 10) & 0x3f) == TRB_TRANSFER_EVENT) {
            u32 slot = (e.d3 >> 24) & 0xff;
            u32 dci = (e.d3 >> 16) & 0x1f;
            u32 code = (e.d2 >> 24) & 0xff;

            if (slot == d->slot && dci == d->ep_in_dci) {
                d->bt_pending = false;
                return (code == CC_SUCCESS || code == CC_SHORT_PACKET) ? 0
                    : -1;
            }
        }
        xhci_async_event(&e);
    }
    return -1;
}

/* Send one HCI command and wait for its Command Complete or Command Status.
 * On success *evt_out receives the whole event packet (if requested). */
static int xhci_bt_command(struct xhci_dev *d, u16 opcode, const u8 *params,
                           u8 plen, u8 *evt_out, u32 evt_cap)
{
    u8 *cmd = ctrl_buf;
    int cc;

    if (3u + plen > 256)
        return -1;
    cmd[0] = (u8)(opcode & 0xff);
    cmd[1] = (u8)(opcode >> 8);
    cmd[2] = plen;
    if (plen)
        memcpy(cmd + 3, params, plen);
    cc = xhci_control(d, 0x20, 0x00, 0, 0, (u16)(3 + plen), cmd);
    if (cc != CC_SUCCESS)
        return -1;
    for (u32 attempt = 0; attempt < 6; attempt++) {
        u8 *b = d->report;
        u32 len;

        if (xhci_bt_wait(d, 300) != 0)
            continue;
        if (b[0] != 0x04 || b[2] < 1)
            continue;
        if (b[1] == 0x0e && (u16)(b[4] | (b[5] << 8)) == opcode)
            ;
        else if (b[1] == 0x0f && (u16)(b[5] | (b[6] << 8)) == opcode)
            ;
        else
            continue;
        len = 3u + b[2];
        if (evt_out && evt_cap) {
            u32 n = len < evt_cap ? len : evt_cap;

            memcpy(evt_out, b, n);
        }
        return 0;
    }
    return -1;
}

static void xhci_bt_start_inquiry(struct xhci_dev *d)
{
    u8 params[5];

    params[0] = 0x33; /* GIAC LAP 0x9e8b33 */
    params[1] = 0x8b;
    params[2] = 0x9e;
    params[3] = 8;    /* ~10.24 s */
    params[4] = 0;    /* unlimited responses */
    if (xhci_bt_command(d, BT_OP_INQUIRY, params, sizeof(params), NULL,
                        0) != 0) {
        pr_err("xhci: bt inquiry failed slot=%u\n", d->slot);
        bt_scan_finished();
        return;
    }
    bt_scan_started();
    pr_info("xhci: bt inquiry started slot=%u\n", d->slot);
    xhci_bt_arm(d);
}

static void btmgmt_thread(void *arg)
{
    struct xhci_dev *d = arg;

    for (;;) {
        sched_sleep_ms(100);
        if (!bt_scan_take())
            continue;
        if (!d || !d->used || !d->bt_ready)
            continue;
        {
            u64 flags = spin_lock_irqsave(&xhci_io_lock);

            if (d->used && d->bt_ready)
                xhci_bt_start_inquiry(d);
            spin_unlock_irqrestore(&xhci_io_lock, flags);
        }
    }
}

static int xhci_bt_init(struct xhci_dev *d, u32 speed, u32 port, u32 *slot)
{
    u8 evt[64];
    u8 mask[8];
    u8 version = 0;
    u16 vendor = 0;
    u32 interval = d->ep_in_interval;
    int cc;

    if (speed >= 3)
        interval = interval ? interval - 1 : 0;
    if (interval > 15)
        interval = 15;
    xhci_input_ctx((1u << 0) | (1u << d->ep_in_dci), 0, d->config_value,
                   d->iface, d->ep_in_dci, speed, port, d->ep0_mps,
                   d->ep0.phys, d->ep_in_dci, EP_TYPE_INT_IN, d->ep_in_mps,
                   interval, d->epin.phys, 1);
    cc = xhci_cmd_submit("configure-bt", (u32)inctx_phys,
                         (u32)(inctx_phys >> 32), 0,
                         TRB_CONFIGURE_ENDPOINT, d->slot << 24, slot);
    pr_info("xhci: slot %u configure-bt cc=%u dci=%u\n", d->slot, cc,
            d->ep_in_dci);
    if (cc != CC_SUCCESS)
        return -1;

    d->bt_ready = true;
    if (xhci_bt_command(d, BT_OP_RESET, NULL, 0, NULL, 0) != 0) {
        pr_err("xhci: bt reset failed slot=%u\n", d->slot);
        return -1;
    }
    pr_info("xhci: bt reset ok slot=%u\n", d->slot);
    if (xhci_bt_command(d, BT_OP_READ_LOCAL_VERSION, NULL, 0, evt,
                        sizeof(evt)) == 0) {
        version = evt[7];
        vendor = (u16)(evt[11] | (evt[12] << 8));
        pr_info("xhci: bt local version hci=%u vendor=%u\n", version,
                vendor);
    }
    if (xhci_bt_command(d, BT_OP_READ_BUFFER_SIZE, NULL, 0, evt,
                        sizeof(evt)) == 0) {
        d->bt_acl_mtu = (u16)(evt[7] | (evt[8] << 8));
        pr_info("xhci: bt acl mtu=%u\n", d->bt_acl_mtu);
    }
    if (xhci_bt_command(d, BT_OP_READ_BD_ADDR, NULL, 0, evt,
                        sizeof(evt)) == 0) {
        u8 addr[6];
        u8 rev[6];

        memcpy(addr, evt + 7, 6);
        for (u32 i = 0; i < 6; i++)
            rev[i] = addr[5 - i];
        memcpy(d->bt_addr, rev, 6);
        bt_adapter_up(rev, version, vendor);
    } else {
        pr_err("xhci: bt read bd_addr failed, adapter limited\n");
        memset(d->bt_addr, 0, sizeof(d->bt_addr));
        bt_adapter_up(d->bt_addr, version, vendor);
    }
    memset(mask, 0xff, sizeof(mask));
    mask[5] = 0x1f;
    mask[6] = 0x00;
    mask[7] = 0x00;
    if (xhci_bt_command(d, BT_OP_SET_EVENT_MASK, mask, sizeof(mask), NULL,
                        0) != 0)
        pr_warn("xhci: bt set event mask failed\n");
    xhci_bt_arm(d);
    bt_request_scan();
    kthread_create("btmgmt", btmgmt_thread, d);
    pr_info("xhci: bluetooth HCI ready slot=%u port=%u\n", d->slot, d->port);
    return 0;
}

static bool xhci_bt_event(const struct xhci_trb *e)
{
    u32 slot = (e->d3 >> 24) & 0xff;
    u32 dci = (e->d3 >> 16) & 0x1f;
    u32 code = (e->d2 >> 24) & 0xff;
    struct xhci_dev *d = xhci_dev_by_slot(slot);

    if (!d || !d->bt_ready || dci != d->ep_in_dci)
        return false;
    d->bt_pending = false;
    if (code == CC_SUCCESS || code == CC_SHORT_PACKET) {
        u8 *b = d->report;

        if (b[0] == 0x04 && (b[1] == 0x22 || b[1] == 0x02) && b[2] >= 1) {
            u32 n = b[3];
            u32 stride = b[1] == 0x22 ? 15 : 14;
            u32 off = 4;

            for (u32 i = 0; i < n && off + stride <= 3u + b[2]; i++,
                     off += stride) {
                u8 addr[6];

                for (u32 j = 0; j < 6; j++)
                    addr[j] = b[off + 5 - j];
                bt_scan_note(addr, b[1] == 0x22 ? (s8)b[off + 14] : 0);
            }
        } else if (b[0] == 0x04 && b[1] == 0x01) {
            bt_scan_finished();
        }
    }
    xhci_bt_arm(d);
    return true;
}

static u32 xhci_port_read(u32 portnr)
{
    return xhci_rd(xhci_op + XHCI_PORTS + (portnr - 1) * 0x10);
}

static void xhci_port_write(u32 portnr, u32 value)
{
    xhci_wr(xhci_op + XHCI_PORTS + (portnr - 1) * 0x10, value);
}

/*
 * Reset a connected port if it is not already enabled.  QEMU pre-enables USB2
 * ports after HCRST, so the reset is skipped there; on real hardware the port
 * reset is what moves the device to the Enabled state before Enable Slot.
 */
static int xhci_port_reset(u32 portnr, u32 *speed_out)
{
    u32 sc = xhci_port_read(portnr);
    u32 i;

    if (!(sc & XHCI_PORT_CCS))
        return -1;
    if (!(sc & XHCI_PORT_PED)) {
        xhci_port_write(portnr, XHCI_PORT_PR);
        for (i = 0; i < 200000; i++) {
            sc = xhci_port_read(portnr);
            if ((sc & XHCI_PORT_PRC) ||
                (!(sc & XHCI_PORT_PR) && (sc & XHCI_PORT_PED)))
                break;
            xhci_spin(20);
        }
        if (!(sc & XHCI_PORT_PED)) {
            pr_err("xhci: port %u reset failed portsc=%x\n", portnr, sc);
            return -1;
        }
        xhci_port_write(portnr, XHCI_PORT_CHANGES & sc);
        sc = xhci_port_read(portnr);
    }
    *speed_out = (sc >> 10) & 0xf;
    pr_info("xhci: port %u ready portsc=%08x speed=%u\n", portnr, sc,
            *speed_out);
    return 0;
}

static void xhci_port_event(const struct xhci_trb *e)
{
    pr_debug("xhci: port status event port=%u\n", (e->d0 >> 24) & 0xff);
}

static void xhci_hw_clear_changes(u32 portnr, u32 sc)
{
    u32 changes = sc & XHCI_PORT_CHANGES;

    if (changes)
        xhci_port_write(portnr, changes);
}

static int xhci_hw_reset(void)
{
    u32 sts = 0;
    u32 i;

    xhci_wr(xhci_op + XHCI_USBCMD, 0);
    xhci_spin(1000);
    xhci_wr(xhci_op + XHCI_USBCMD, XHCI_CMD_RESET);
    for (i = 0; i < 200000; i++) {
        if (!(xhci_rd(xhci_op + XHCI_USBCMD) & XHCI_CMD_RESET))
            break;
        xhci_spin(20);
    }
    if (xhci_rd(xhci_op + XHCI_USBCMD) & XHCI_CMD_RESET) {
        pr_err("xhci: HCRST did not clear\n");
        return -1;
    }
    for (i = 0; i < 200000; i++) {
        sts = xhci_rd(xhci_op + XHCI_USBSTS);
        if (!(sts & XHCI_STS_CNR) && (sts & XHCI_STS_HALT))
            break;
        xhci_spin(20);
    }
    if ((sts & XHCI_STS_CNR) || !(sts & XHCI_STS_HALT)) {
        pr_err("xhci: controller not halted sts=%08x\n", sts);
        return -1;
    }
    return 0;
}

static void xhci_mouse_q_push(const struct usbmouse_report *r)
{
    u64 flags = irq_save();
    u32 next = (mouse_q_head + 1) % MOUSE_QDEPTH;

    if (next == mouse_q_tail) {
        mouse_dropped++;
    } else {
        mouse_q[mouse_q_head] = *r;
        mouse_q[mouse_q_head].seq = ++mouse_seq;
        mouse_q_head = next;
    }
    irq_restore(flags);
}

int usbmouse_poll(struct usbmouse_report *out)
{
    u64 flags = irq_save();
    int ret = 0;

    if (out && mouse_q_tail != mouse_q_head) {
        *out = mouse_q[mouse_q_tail];
        mouse_q_tail = (mouse_q_tail + 1) % MOUSE_QDEPTH;
        ret = 1;
    }
    irq_restore(flags);
    return ret;
}

bool usbmouse_present(void)
{
    for (u32 i = 0; i < XHCI_MAX_DEV; i++) {
        if (xhci_devs[i].used && xhci_devs[i].ready &&
            xhci_devs[i].kind == HID_KIND_MOUSE)
            return true;
    }
    return false;
}

void usbmouse_summary(struct usbmouse_state *out)
{
    u64 flags;

    if (!out)
        return;
    memset(out, 0, sizeof(*out));
    flags = irq_save();
    out->seq = mouse_seq;
    out->dropped = mouse_dropped;
    for (u32 i = 0; i < XHCI_MAX_DEV; i++) {
        struct xhci_dev *d = &xhci_devs[i];

        if (!d->used || d->kind != HID_KIND_MOUSE)
            continue;
        out->present = d->ready;
        out->reports += d->reports;
        out->buttons = d->buttons;
        out->x += d->mx;
        out->y += d->my;
        out->wheel += d->wheel;
        out->slot = d->slot;
    }
    irq_restore(flags);
}

static void xhci_decode_mouse(struct xhci_dev *d, const u8 *r, u32 len,
                              u32 buf)
{
    struct usbmouse_report ev;
    s32 dx;
    s32 dy;
    s32 wheel;

    if (len < 3)
        return;
    dx = (s32)(s8)r[1];
    dy = (s32)(s8)r[2];
    wheel = len >= 4 ? (s32)(s8)r[3] : 0;

    d->reports++;
    d->buttons = r[0] & 0x07;
    d->mx += dx;
    d->my += dy;
    d->wheel += wheel;
    ev.seq = 0;
    ev.buttons = d->buttons;
    ev.dx = dx;
    ev.dy = dy;
    ev.wheel = wheel;
    ev.len = len;
    xhci_mouse_q_push(&ev);
}

static u32 hid_usage_to_ps2(u8 u)
{
    static const u8 letters[26] = {
        0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19,
        0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26,
        0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x32
    };

    if (u >= 0x04 && u <= 0x1D)
        return letters[u - 0x04];
    if (u >= 0x1E && u <= 0x27)
        return 0x02u + (u - 0x1E);
    if (u >= 0x3A && u <= 0x45) {
        if (u == 0x44) return 0x57; /* F11 */
        if (u == 0x45) return 0x58; /* F12 */
        return 0x3Bu + (u - 0x3A);
    }
    switch (u) {
    case 0x28: return 0x1C;
    case 0x29: return 0x01;
    case 0x2A: return 0x0E;
    case 0x2B: return 0x0F;
    case 0x2C: return 0x39;
    case 0x2D: return 0x0C;
    case 0x2E: return 0x0D;
    case 0x2F: return 0x1A;
    case 0x30: return 0x1B;
    case 0x31: return 0x2B;
    case 0x33: return 0x27;
    case 0x34: return 0x28;
    case 0x35: return 0x29;
    case 0x36: return 0x33;
    case 0x37: return 0x34;
    case 0x38: return 0x35;
    case 0x39: return 0x3A;
    case 0x46: return 0x137;
    case 0x47: return 0x46;
    case 0x48: return 0x146;
    case 0x49: return 0x152;
    case 0x4A: return 0x147;
    case 0x4B: return 0x149;
    case 0x4C: return 0x153;
    case 0x4D: return 0x14F;
    case 0x4E: return 0x151;
    case 0x4F: return 0x14D;
    case 0x50: return 0x14B;
    case 0x51: return 0x150;
    case 0x52: return 0x148;
    case 0x53: return 0x145;
    case 0x54: return 0x135;
    case 0x55: return 0x37;
    case 0x56: return 0x4A;
    case 0x57: return 0x4E;
    case 0x58: return 0x11C;
    case 0x59: return 0x02;
    case 0x5A: return 0x03;
    case 0x5B: return 0x04;
    case 0x5C: return 0x05;
    case 0x5D: return 0x06;
    case 0x5E: return 0x07;
    case 0x5F: return 0x08;
    case 0x60: return 0x09;
    case 0x61: return 0x0A;
    case 0x62: return 0x0B;
    case 0x63: return 0x53;
    default: return 0;
    }
}

static void xhci_decode_keyboard(struct xhci_dev *d, const u8 *r, u32 len)
{
    static const char letters[] = "abcdefghijklmnopqrstuvwxyz";
    static const char digits[] = "1234567890";
    static const char shift_digits[] = "!@#$%^&*()";
    static const u16 mod_ps2[8] = {
        0x01D, 0x02A, 0x038, 0x15B, 0x11D, 0x036, 0x138, 0x15C
    };
    bool shift = (r[0] & 0x22) != 0;
    bool ctrl = (r[0] & 0x01) != 0;
    bool alt = (r[0] & 0x04) != 0;
    bool gui = (r[0] & 0x88) != 0;
    if (len < 8)
        return;
    /* Raw press/release edges for GUI clients that need key-up events. */
    {
        u8 changed = (u8)(d->last_mods ^ r[0]);

        for (int b = 0; b < 8; b++) {
            if (changed & (1u << b))
                keyboard_raw_push(mod_ps2[b], (r[0] >> b) & 1);
        }
        for (int i = 2; i < 8; i++) {
            u8 key = r[i];
            bool prev = false;
            u32 code;

            if (!key)
                continue;
            for (int j = 0; j < 6; j++)
                if (d->last_keys[j] == key)
                    prev = true;
            if (!prev) {
                code = hid_usage_to_ps2(key);
                if (code)
                    keyboard_raw_push(code, 1);
            }
        }
        for (int j = 0; j < 6; j++) {
            u8 key = d->last_keys[j];
            bool cur = false;
            u32 code;

            if (!key)
                continue;
            for (int i = 2; i < 8; i++)
                if (r[i] == key)
                    cur = true;
            if (!cur) {
                code = hid_usage_to_ps2(key);
                if (code)
                    keyboard_raw_push(code, 0);
            }
        }
    }
    /* Windows/Command keys are modifier bits in HID reports, not keycodes:
     * synthesize the desktop Meta key event (0x80) on the press edge. */
    if ((r[0] & 0x88) && !(d->last_mods & 0x88))
        keyboard_inject_byte(0x80);
    d->last_mods = r[0];
    for (u32 i = 2; i < 8; i++) {
        u8 key = r[i];
        bool seen = false;
        int c = 0;
        u32 now = (u32)time_uptime_ms();

        if (!key)
            continue;
        for (u32 j = 0; j < 6; j++) {
            if (d->last_keys[j] == key && now - d->last_seen[j] < 80)
                seen = true;
        }
        if (seen)
            continue;
        if (key >= 0x04 && key <= 0x1d) {
            char ch = letters[key - 0x04];

            c = shift ? ch - 'a' + 'A' : ch;
            if (gui) {
                c = ch == 'e' ? 0x82 : ch == 'd' ? 0x83 :
                    ch == 'l' ? 0x84 : ch == 'r' ? 0x85 :
                    ch == 'i' ? 0x8a : ch == 'a' ? 0x8b :
                    ch == 'w' ? 0x8e :
                    (ch == 's' && shift) ? 0x8c : c;
            } else if (ctrl && alt && ch == 't') {
                c = 0x89;
            } else if (ctrl && alt && ch == 'l') {
                c = 0x8f;
            } else if (ctrl)
                c = ch - 'a' + 1;
        } else if (key >= 0x1e && key <= 0x27) {
            u32 k = key - 0x1e;

            c = shift ? shift_digits[k] : digits[k];
            if (gui && k < 9)
                c = 0xc1 + (int)k;
        } else {
            switch (key) {
            case 0x28: c = '\n'; break;
            case 0x29:
                if (ctrl && alt)
                    c = 0x92;
                else
                    c = 0x1b;
                break;
            case 0x2a: c = 0x7f; break;
            case 0x2c:
                if (gui) {
                    keyboard_inject_byte(0x8d);
                    continue;
                }
                if (ctrl) {
                    keyboard_inject_byte(0x91); /* Ctrl+Space: IME toggle */
                    continue;
                }
                c = ' ';
                break;
            case 0x2d: c = shift ? '_' : '-'; break;
            case 0x2e: c = shift ? '+' : '='; break;
            case 0x2f: c = shift ? '{' : '['; break;
            case 0x30: c = shift ? '}' : ']'; break;
            case 0x31: c = shift ? '|' : '\\'; break;
            case 0x33: c = shift ? ':' : ';'; break;
            case 0x34: c = shift ? '"' : '\''; break;
            case 0x35: c = shift ? '~' : '`'; break;
            case 0x36: c = shift ? '<' : ','; break;
            case 0x37: c = shift ? '>' : '.'; break;
            case 0x38: c = shift ? '?' : '/'; break;
            case 0x3b:
                if (alt)
                    keyboard_inject_byte(0x8d); /* Alt+F2: run dialog */
                continue;
            case 0x43:
                if (shift)
                    keyboard_inject_byte(0x93); /* Shift+F10 menu */
                continue;
            case 0x65:
                keyboard_inject_byte(0x93); /* Menu key */
                continue;
            case 0x3d:
                if (alt)
                    keyboard_inject_byte(0x88);
                continue;
            case 0x2b:
                if (gui)
                    keyboard_inject_byte(0x86);
                else if (alt)
                    keyboard_inject_byte(shift ? 0x87 : 0x86);
                else
                    keyboard_inject_byte('\t');
                continue;
            /* USB HID usage page 0x07 navigation keys. */
            case 0x4f: /* Right Arrow */
                if (gui) { keyboard_inject_byte(0xa4); continue; }
                keyboard_inject_byte(0x1b); keyboard_inject_byte('['); keyboard_inject_byte('C'); continue;
            case 0x50: /* Left Arrow */
                if (gui) { keyboard_inject_byte(0xa3); continue; }
                keyboard_inject_byte(0x1b); keyboard_inject_byte('['); keyboard_inject_byte('D'); continue;
            case 0x51: /* Down Arrow */
                if (gui) { keyboard_inject_byte(0xa2); continue; }
                keyboard_inject_byte(0x1b); keyboard_inject_byte('['); keyboard_inject_byte('B'); continue;
            case 0x52: /* Up Arrow */
                if (gui) { keyboard_inject_byte(0xa1); continue; }
                keyboard_inject_byte(0x1b); keyboard_inject_byte('['); keyboard_inject_byte('A'); continue;
            case 0x4a: keyboard_inject_byte(0x1b); keyboard_inject_byte('['); keyboard_inject_byte('H'); continue; /* Home */
            case 0x4c: keyboard_inject_byte(0xd7); continue; /* Delete */
            case 0x4d: keyboard_inject_byte(0x1b); keyboard_inject_byte('['); keyboard_inject_byte('F'); continue; /* End */
            case 0x4b: keyboard_inject_byte(0x1b); keyboard_inject_byte('['); keyboard_inject_byte('A'); continue; /* PageUp */
            case 0x4e: keyboard_inject_byte(0x1b); keyboard_inject_byte('['); keyboard_inject_byte('B'); continue; /* PageDown */
            case 0xe3: case 0xe7: c = 0x80; break;
            default: break;
            }
        }
        if (!c)
            continue;
        keyboard_inject_byte((u8)c);
    }
    for (u32 i = 0; i < 6; i++) {
        if (d->last_keys[i] != r[2 + i]) {
            d->last_keys[i] = r[2 + i];
            d->last_seen[i] = (u32)time_uptime_ms();
        }
    }
}

static void xhci_hid_submit(struct xhci_dev *d, u32 buf)
{
    u64 p = d->report_phys + (u64)buf * HID_BUF_SIZE;

    xhci_ring_put(&d->epin, (u32)p, (u32)(p >> 32), d->ep_in_mps,
                  TRB_NORMAL, TRB_IOC);
    d->ep_in_outstanding++;
    xhci_doorbell(d->slot, (u32)d->ep_in_dci << 16);
}

static void xhci_hid_arm_all(struct xhci_dev *d)
{
    if (!d->ready)
        return;
    for (u32 b = 0; b < HID_BUFS; b++)
        xhci_hid_submit(d, b);
}

static bool xhci_hid_buf_of(struct xhci_dev *d, const struct xhci_trb *e,
                            u32 *buf)
{
    u64 trb = (u64)e->d0 | ((u64)e->d1 << 32);
    u64 end = d->epin.phys + (u64)d->epin.ntrbs * 16;
    u64 baddr;

    if (trb < d->epin.phys || trb >= end)
        return false;
    const struct xhci_trb *t = (const struct xhci_trb *)
        ((const u8 *)d->epin.trbs + (trb - d->epin.phys));

    baddr = (u64)t->d0 | ((u64)t->d1 << 32);
    if (baddr < d->report_phys ||
        baddr >= d->report_phys + HID_BUFS * HID_BUF_SIZE)
        return false;
    *buf = (u32)((baddr - d->report_phys) / HID_BUF_SIZE);
    return true;
}

/*
 * A failed interrupt-IN completion leaves the endpoint state undefined, so the
 * slot is torn down and re-enumerated from the hotplug scan.  Commands cannot
 * be issued from here because the event ring may be inside a command wait;
 * only flag the device.
 */
static void xhci_hid_event(const struct xhci_trb *e)
{
    u32 slot = (e->d3 >> 24) & 0xff;
    u32 dci = (e->d3 >> 16) & 0x1f;
    u32 code = (e->d2 >> 24) & 0xff;
    u32 residual = e->d2 & 0xffffff;
    struct xhci_dev *d = xhci_dev_by_slot(slot);
    u32 buf = 0;
    bool have_buf;

    if (!d || !d->ready || dci != d->ep_in_dci) {
        pr_debug("xhci: stray transfer event slot=%u dci=%u code=%u\n", slot,
                 dci, code);
        return;
    }
    if (d->ep_in_outstanding)
        d->ep_in_outstanding--;
    have_buf = xhci_hid_buf_of(d, e, &buf);
    if (code == CC_SUCCESS || code == CC_SHORT_PACKET) {
        u32 got = d->ep_in_mps > residual ? d->ep_in_mps - residual : 0;
        u8 rep[HID_BUF_SIZE];

        memcpy(rep, d->report + (have_buf ? buf : 0) * HID_BUF_SIZE,
               sizeof(rep));
        if (d->kind == HID_KIND_MOUSE) {
            xhci_decode_mouse(d, rep, MIN(got, (u32)sizeof(rep)), buf);
        } else {
            xhci_decode_keyboard(d, rep, sizeof(rep));
        }
        if (have_buf) {
            xhci_hid_submit(d, buf);
        } else {
            /* Keep the interrupt endpoint armed even if a completion cannot
             * be mapped back to its descriptor; otherwise typing dies after
             * the initial batch of buffers drains. */
            xhci_hid_submit(d, d->hid_buf_next % HID_BUFS);
            d->hid_buf_next++;
        }
    } else {
        pr_err("xhci: hid transfer failed slot=%u code=%u, scheduling "
               "recovery\n", slot, code);
        d->ready = false;
        d->recover = true;
    }
}

void usbhid_poll(void)
{
    struct xhci_trb e;

    if (!xhci_started)
        return;
    while (xhci_event_pop(&e)) {
        u32 etype = (e.d3 >> 10) & 0x3f;

        if (etype == TRB_TRANSFER_EVENT || etype == TRB_PORT_STATUS) {
            xhci_async_event(&e);
            continue;
        }
        pr_debug("xhci: poll event type=%u code=%u\n", etype,
                 (e.d2 >> 24) & 0xff);
    }
}

static void xhci_dev_rings_reset(struct xhci_dev *d)
{
    memset(d->ep0.trbs, 0, PAGE_SIZE);
    memset(d->epin.trbs, 0, PAGE_SIZE);
    memset(d->epout.trbs, 0, PAGE_SIZE);
    memset(d->report, 0, PAGE_SIZE);
    memset(d->bot_buf, 0, PAGE_SIZE);
    d->ep0.enq = 0;
    d->ep0.cycle = 1;
    d->epin.enq = 0;
    d->epin.cycle = 1;
    d->epout.enq = 0;
    d->epout.cycle = 1;
    d->ep_in_outstanding = 0;
    d->storage_ready = false;
    memset(d->last_keys, 0, sizeof(d->last_keys));
}

static void xhci_dev_release(struct xhci_dev *d)
{
    u32 slot = d->slot;

    d->ready = false;
    d->recover = false;
    if (slot && dcbaap) {
        ((u32 *)dcbaap)[slot * 2] = 0;
        ((u32 *)dcbaap)[slot * 2 + 1] = 0;
        cpu_mfence();
    }
    if (d->storage_ready) {
        blkdev_unregister(&d->blk);
        d->storage_ready = false;
    }
    if (d->ecm_ready) {
        bool was_default = netdev_default() == &d->net;
        u32 left = netdev_count();

        netdev_unregister(&d->net);
        d->ecm_ready = false;
        if (was_default && left <= 1)
            net_dhcp_clear();
    }
    if (d->bt_ready) {
        d->bt_ready = false;
        d->bt_pending = false;
        bt_adapter_down();
    }
    for (u32 i = 0; i < USB_NET_RX_QLEN; i++) {
        if (d->rx_page[i]) {
            free_pages_va(d->rx_page[i], 0);
            d->rx_page[i] = NULL;
            d->rx_page_phys[i] = 0;
        }
    }
    if (d->rx_copy) {
        free_pages_va(d->rx_copy, 0);
        d->rx_copy = NULL;
        d->rx_copy_phys = 0;
    }
    if (d->tx_buf) {
        free_pages_va(d->tx_buf, 0);
        d->tx_buf = NULL;
        d->tx_buf_phys = 0;
    }
    d->rx_head = 0;
    d->rx_tail = 0;
    d->rx_pending = false;
    if (d->ep0.trbs && d->epin.trbs && d->report)
        xhci_dev_rings_reset(d);
    d->used = false;
    d->slot = 0;
    d->kind = HID_KIND_NONE;
    d->route = 0;
    d->parent_slot = 0;
    d->hub_port = 0;
    d->is_hub = false;
    d->hub_nports = 0;
    d->hub_conn = 0;
    d->buttons = 0;
    d->reports = 0;
    d->mx = 0;
    d->my = 0;
    d->wheel = 0;
}

static void xhci_slot_disable(struct xhci_dev *d)
{
    u32 slot = d->slot;
    int cc;

    if (!d->used || !slot)
        return;
    cc = xhci_cmd_submit("disable-slot", 0, 0, 0, TRB_DISABLE_SLOT,
                         slot << 24, NULL);
    pr_info("xhci: disable-slot slot=%u cc=%d\n", slot, cc);
    xhci_dev_release(d);
}

static void xhci_slot_disable_tree(struct xhci_dev *d)
{
    for (u32 i = 0; i < XHCI_MAX_DEV; i++) {
        struct xhci_dev *child = &xhci_devs[i];

        if (child->used && child->parent_slot == d->slot)
            xhci_slot_disable_tree(child);
    }
    xhci_slot_disable(d);
}

/*
 * Parse the configuration descriptor attached to the first HID interface and
 * classify it as boot keyboard or boot mouse.  One interface per device is
 * supported (QEMU usb-kbd/usb-mouse are single-interface devices).
 */
static bool xhci_parse_config(struct xhci_dev *d, const u8 *desc, u32 len)
{
    u32 off = 0;
    bool cur_hid = false;
    bool cur_storage = false;
    bool cur_hub = false;
    bool cur_ecm_ctrl = false;
    bool cur_ecm_data = false;
    bool cur_rndis_ctrl = false;
    bool cur_rndis_data = false;
    bool cur_bt = false;
    u8 cur_alt = 0;
    bool have_hid = false;
    bool have_storage = false;
    bool have_hub = false;
    bool have_ecm_ctrl = false;
    bool have_rndis_ctrl = false;
    bool have_rndis_data = false;
    bool have_bt = false;

    d->config_value = 0;
    d->iface = 0;
    d->ctrl_iface = 0;
    d->ecm_alt = 0;
    d->ecm_mtu = 0;
    d->ecm_mac_str = 0;
    d->ep_in_dci = 0;
    d->ep_in_mps = 0;
    d->ep_in_interval = 0;
    d->ep_out_dci = 0;
    d->ep_out_mps = 0;
    d->kind = HID_KIND_NONE;

    while (off + 2 <= len) {
        u8 blen = desc[off];
        u8 btype = desc[off + 1];

        if (blen < 2 || off + blen > len)
            break;
        if (btype == USB_DESC_CONFIG && blen >= 9) {
            d->config_value = desc[off + 5];
        } else if (btype == USB_DESC_INTERFACE && blen >= 9) {
            u8 cls = desc[off + 5];
            u8 sub = desc[off + 6];
            u8 proto = desc[off + 7];

            cur_alt = desc[off + 3];
            cur_hid = (cls == 3);
            cur_storage = (cls == 8 && sub == 6 && proto == 0x50);
            cur_hub = (cls == USB_CLASS_HUB);
            cur_ecm_ctrl = (cls == 2 && sub == 6);
            cur_rndis_ctrl = (cls == 0xe0 && sub == 1 && proto == 3) ||
                (cls == 2 && sub == 2 && proto == 0xff);
            cur_bt = (cls == 0xe0 && sub == 1 && proto == 1);
            cur_ecm_data = (cls == 0x0a);
            cur_rndis_data = (cls == 0x0a);
            if (cur_bt && !have_bt) {
                have_bt = true;
                d->iface = desc[off + 2];
                d->kind = HID_KIND_BT;
                pr_info("xhci: interface %u bluetooth hci\n", d->iface);
            } else if (cur_ecm_ctrl && !have_ecm_ctrl) {
                have_ecm_ctrl = true;
                d->ctrl_iface = desc[off + 2];
                d->kind = HID_KIND_ECM;
                pr_info("xhci: interface %u cdc-ecm control\n",
                        d->ctrl_iface);
            } else if (cur_rndis_ctrl && !have_rndis_ctrl) {
                have_rndis_ctrl = true;
                d->ctrl_iface = desc[off + 2];
                d->kind = HID_KIND_RNDIS;
                pr_info("xhci: interface %u rndis control\n",
                        d->ctrl_iface);
            } else if (cur_ecm_data && cur_alt > 0) {
                d->iface = desc[off + 2];
                d->ecm_alt = cur_alt;
                d->kind = HID_KIND_ECM;
                pr_info("xhci: interface %u cdc data alt=%u\n", d->iface,
                        d->ecm_alt);
            } else if (cur_rndis_data && !have_rndis_data) {
                have_rndis_data = true;
                d->iface = desc[off + 2];
                d->ecm_alt = cur_alt;
                d->kind = HID_KIND_RNDIS;
                pr_info("xhci: interface %u rndis data alt=%u\n", d->iface,
                        d->ecm_alt);
            } else if (cur_hub && !have_hub) {
                have_hub = true;
                d->iface = desc[off + 2];
                d->kind = HID_KIND_HUB;
                pr_info("xhci: interface %u hub proto=%u\n", d->iface,
                        proto);
            } else if (cur_storage && !have_storage) {
                have_storage = true;
                d->iface = desc[off + 2];
                d->kind = HID_KIND_STORAGE;
                pr_info("xhci: interface %u mass-storage subclass=%u proto=%u\n",
                        d->iface, sub, proto);
            } else if (cur_hid && !have_hid) {
                have_hid = true;
                d->iface = desc[off + 2];
                if (sub == 1 && proto == 2)
                    d->kind = HID_KIND_MOUSE;
                else if (sub == 1)
                    d->kind = HID_KIND_KEYBOARD;
                pr_info("xhci: interface %u hid subclass=%u proto=%u kind=%s\n",
                        d->iface, sub, proto, xhci_kind_name(d->kind));
            }
        } else if (btype == 0x24 && blen >= 13 && desc[off + 2] == 0x0f) {
            /* CDC Ethernet Networking functional descriptor */
            u16 seg = (u16)(desc[off + 8] | (desc[off + 9] << 8));

            d->ecm_mac_str = desc[off + 3];
            if (seg > NET_ETH_HLEN) {
                u32 mtu = seg - NET_ETH_HLEN;

                d->ecm_mtu = mtu > NETDEV_MTU ? NETDEV_MTU : mtu;
            }
        } else if (btype == USB_DESC_ENDPOINT && blen >= 7) {
            u8 addr = desc[off + 2];
            u8 attr = desc[off + 3];
            u16 mps = (u16)(desc[off + 4] | (desc[off + 5] << 8));

            if ((cur_storage || (cur_ecm_data && cur_alt > 0) ||
                 (cur_rndis_data && d->kind == HID_KIND_RNDIS)) &&
                (attr & 3) == 2) {
                if (addr & 0x80) {
                    if (!d->ep_in_dci) {
                        d->ep_in_dci = ((u32)(addr & 0x0f) << 1) | 1;
                        d->ep_in_mps = mps & 0x7ff;
                        d->ep_in_interval = 1;
                        pr_info("xhci: bulk IN ep=0x%02x dci=%u mps=%u\n",
                                addr, d->ep_in_dci, d->ep_in_mps);
                    }
                } else if (!d->ep_out_dci) {
                    d->ep_out_dci = (u32)(addr & 0x0f) << 1;
                    d->ep_out_mps = mps & 0x7ff;
                    pr_info("xhci: bulk OUT ep=0x%02x dci=%u mps=%u\n",
                            addr, d->ep_out_dci, d->ep_out_mps);
                }
            } else if ((cur_hid || cur_bt) && !d->ep_in_dci &&
                       (addr & 0x80) && (attr & 3) == 3) {
                d->ep_in_dci = ((u32)(addr & 0x0f) << 1) | 1;
                d->ep_in_mps = mps & 0x7ff;
                d->ep_in_interval = desc[off + 6];
                pr_info("xhci: hid interrupt IN ep=0x%02x dci=%u mps=%u "
                        "interval=%u\n", addr, d->ep_in_dci, d->ep_in_mps,
                        d->ep_in_interval);
            }
        }
        off += blen;
    }
    if (d->kind == HID_KIND_STORAGE)
        return d->ep_in_dci != 0 && d->ep_out_dci != 0;
    if (d->kind == HID_KIND_HUB)
        return d->config_value != 0;
    if (d->kind == HID_KIND_ECM)
        return have_ecm_ctrl && d->iface != 0 && d->ecm_alt > 0 &&
            d->ep_in_dci != 0 && d->ep_out_dci != 0 && d->config_value != 0;
    if (d->kind == HID_KIND_RNDIS)
        return have_rndis_ctrl && have_rndis_data && d->ep_in_dci != 0 &&
            d->ep_out_dci != 0 && d->config_value != 0;
    if (d->kind == HID_KIND_BT)
        return have_bt && d->ep_in_dci != 0 && d->config_value != 0;
    return d->ep_in_dci != 0 && d->kind != HID_KIND_NONE;
}

static int xhci_kind_rank(u32 kind)
{
    const char *cmd = boot_cmdline();

    /* Test/diagnostic override: usbnet=rndis prefers the RNDIS
     * configuration when a device offers both RNDIS and CDC-ECM. */
    if (cmd && strstr(cmd, "usbnet=rndis")) {
        if (kind == HID_KIND_RNDIS)
            return 0;
        if (kind == HID_KIND_ECM)
            return 5;
    }
    if (kind == HID_KIND_ECM)
        return 0;
    if (kind == HID_KIND_RNDIS)
        return 1;
    if (kind == HID_KIND_STORAGE)
        return 2;
    if (kind == HID_KIND_HUB)
        return 3;
    if (kind == HID_KIND_KEYBOARD || kind == HID_KIND_MOUSE)
        return 4;
    if (kind == HID_KIND_BT)
        return 5;
    return 9;
}

/* Fetch one configuration descriptor into ctrl_buf. */
static int xhci_fetch_config(struct xhci_dev *d, u32 index, u32 *total_out)
{
    int cc;
    u32 total;

    memset(ctrl_buf, 0, PAGE_SIZE);
    cc = xhci_control(d, 0x80, USB_REQ_GET_DESCRIPTOR,
                      (u16)(0x0200 | index), 0, 9, ctrl_buf);
    if (cc != CC_SUCCESS && cc != CC_SHORT_PACKET)
        return -1;
    if (ctrl_buf[1] != USB_DESC_CONFIG)
        return -1;
    total = (u32)(ctrl_buf[2] | (ctrl_buf[3] << 8));
    if (total < 9 || total > PAGE_SIZE - 1)
        return -1;
    memset(ctrl_buf, 0, PAGE_SIZE);
    cc = xhci_control(d, 0x80, USB_REQ_GET_DESCRIPTOR,
                      (u16)(0x0200 | index), 0, (u16)total, ctrl_buf);
    if (cc != CC_SUCCESS && cc != CC_SHORT_PACKET)
        return -1;
    *total_out = total;
    return 0;
}

static int xhci_enumerate(struct xhci_dev *d, u32 port, u32 speed,
                          u32 route);

static struct xhci_dev *xhci_hub_child(u32 hub_slot, u32 port)
{
    for (u32 i = 0; i < XHCI_MAX_DEV; i++) {
        struct xhci_dev *d = &xhci_devs[i];

        if (d->used && d->parent_slot == hub_slot && d->hub_port == port)
            return d;
    }
    return NULL;
}

static int xhci_hub_feature(struct xhci_dev *d, u32 port, u32 feature,
                            bool set)
{
    return xhci_control(d, 0x23,
                        set ? USB_REQ_SET_FEATURE : USB_REQ_CLEAR_FEATURE,
                        (u16)feature, (u16)port, 0, ctrl_buf);
}

static int xhci_hub_status(struct xhci_dev *d, u32 port, u16 *status,
                           u16 *change)
{
    u32 cc;

    memset(ctrl_buf, 0, 4);
    cc = xhci_control(d, 0xa3, USB_REQ_GET_STATUS, 0, (u16)port, 4,
                      ctrl_buf);
    if (cc != CC_SUCCESS && cc != CC_SHORT_PACKET)
        return -1;
    *status = (u16)(ctrl_buf[0] | (ctrl_buf[1] << 8));
    if (change)
        *change = (u16)(ctrl_buf[2] | (ctrl_buf[3] << 8));
    return 0;
}

static int xhci_hub_reset_port(struct xhci_dev *d, u32 port, u32 *speed)
{
    u16 status = 0;
    u16 change = 0;
    u32 tries;

    xhci_hub_feature(d, port, USB_HUB_FEATURE_C_PORT_RESET, false);
    if (xhci_hub_feature(d, port, USB_HUB_FEATURE_PORT_RESET, true) != 0)
        return -1;
    for (tries = 0; tries < 100; tries++) {
        if (xhci_hub_status(d, port, &status, &change) == 0 &&
            (change & USB_HUB_CHANGE_RESET))
            break;
        xhci_spin(2000);
    }
    xhci_hub_feature(d, port, USB_HUB_FEATURE_C_PORT_RESET, false);
    for (tries = 0; tries < 50; tries++) {
        if (xhci_hub_status(d, port, &status, &change) == 0 &&
            (status & USB_HUB_PORT_ENABLE))
            break;
        xhci_spin(2000);
    }
    if (change & USB_HUB_CHANGE_CONNECTION)
        xhci_hub_feature(d, port, USB_HUB_FEATURE_C_PORT_CONNECTION, false);
    if (!(status & USB_HUB_PORT_ENABLE)) {
        pr_warn("xhci: hub slot=%u port=%u not enabled status=%x\n",
                d->slot, port, status);
        return -1;
    }
    if (status & USB_HUB_PORT_HIGH_SPEED)
        *speed = 3;
    else if (status & USB_HUB_PORT_LOW_SPEED)
        *speed = 2;
    else
        *speed = 1;
    return 0;
}

static int xhci_hub_init(struct xhci_dev *d);

static void xhci_hub_scan(struct xhci_dev *d)
{
    if (!d->is_hub || !d->hub_nports)
        return;
    for (u32 port = 1; port <= d->hub_nports; port++) {
        u16 status = 0;
        u16 change = 0;
        struct xhci_dev *child;
        u32 speed = 0;

        if (xhci_hub_status(d, port, &status, &change) != 0)
            continue;
        child = xhci_hub_child(d->slot, port);
        if ((status & USB_HUB_PORT_CONNECTION) && !child) {
            u16 conn = (u16)(d->hub_conn | (1u << (port - 1)));

            if (!(status & USB_HUB_PORT_ENABLE)) {
                if (xhci_hub_reset_port(d, port, &speed) != 0)
                    continue;
            } else if (status & USB_HUB_PORT_HIGH_SPEED) {
                speed = 3;
            } else if (status & USB_HUB_PORT_LOW_SPEED) {
                speed = 2;
            } else {
                speed = 1;
            }
            child = xhci_dev_alloc();
            if (!child)
                continue;
            child->parent_slot = d->slot;
            child->hub_port = port;
            child->port = d->port;
            d->hub_conn = conn;
            xhci_hub_feature(d, port,
                             USB_HUB_FEATURE_C_PORT_CONNECTION, false);
            pr_info("xhci: hub slot=%u port=%u child enumerate route=%x "
                    "speed=%u\n", d->slot, port,
                    (d->route << 4) | port, speed);
            if (xhci_enumerate(child, d->port, speed,
                               (d->route << 4) | port) != 0) {
                pr_err("xhci: hub child slot=%u port=%u setup failed\n",
                       d->slot, port);
                xhci_slot_disable(child);
            }
        } else if (!(status & USB_HUB_PORT_CONNECTION) && child) {
            pr_info("xhci: hub slot=%u port=%u disconnected slot=%u\n",
                    d->slot, port, child->slot);
            xhci_slot_disable(child);
            if (port <= 16)
                d->hub_conn &= (u16)~(1u << (port - 1));
        }
        if (change & USB_HUB_CHANGE_CONNECTION)
            xhci_hub_feature(d, port,
                             USB_HUB_FEATURE_C_PORT_CONNECTION, false);
    }
}

static int xhci_hub_init(struct xhci_dev *d)
{
    u32 cc;

    memset(ctrl_buf, 0, PAGE_SIZE);
    cc = xhci_control(d, 0xa0, USB_REQ_GET_DESCRIPTOR, 0x2900, 0, 9,
                      ctrl_buf);
    if (cc != CC_SUCCESS && cc != CC_SHORT_PACKET) {
        pr_err("xhci: hub slot=%u descriptor cc=%d\n", d->slot, cc);
        return -1;
    }
    d->hub_nports = ctrl_buf[2];
    if (d->hub_nports > XHCI_HUB_PORTS)
        d->hub_nports = XHCI_HUB_PORTS;
    if (!d->hub_nports) {
        pr_err("xhci: hub slot=%u reports no ports\n", d->slot);
        return -1;
    }
    d->is_hub = true;
    d->hub_conn = 0;
    pr_info("xhci: hub ready slot=%u ports=%u route=%x\n", d->slot,
            d->hub_nports, d->route);
    for (u32 port = 1; port <= d->hub_nports; port++)
        xhci_hub_feature(d, port, USB_HUB_FEATURE_PORT_POWER, true);
    xhci_spin(20000);
    xhci_hub_scan(d);
    return 0;
}

/*
 * Enumerate one device on a port: Enable Slot, Address Device, descriptors,
 * Set Configuration, boot protocol/idle, Configure Endpoint and arm the
 * interrupt-IN queue.  Runs on the boot thread or the usbhid worker only.
 */
static int xhci_enumerate(struct xhci_dev *d, u32 port, u32 speed, u32 route)
{
    u32 slot = 0;
    u32 cc;
    u32 maxp;
    u32 total;
    u32 interval;
    u32 nconfs = 1;

    xhci_dev_rings_reset(d);
    d->port = port;
    d->route = route;
    xhci_route_ctx = route;
    d->speed = speed;
    d->is_hub = false;
    d->hub_nports = 0;
    d->hub_conn = 0;
    d->kind = HID_KIND_NONE;
    d->ready = false;
    d->recover = false;
    d->reports = 0;
    d->last_mods = 0;
    for (u32 i = 0; i < 6; i++) {
        d->last_keys[i] = 0;
        d->last_seen[i] = 0;
    }
    d->buttons = 0;
    d->mx = 0;
    d->my = 0;
    d->wheel = 0;

    cc = xhci_cmd_submit("enable-slot", 0, 0, 0, TRB_ENABLE_SLOT, 0, &slot);
    pr_info("xhci: enable-slot cc=%u slot=%u port=%u speed=%u\n", cc, slot,
            port, speed);
    if (cc != CC_SUCCESS || !slot)
        return -1;

    d->slot = slot;
    d->used = true;
    if (speed == 3)
        d->ep0_mps = 64;
    else if (speed == 4)
        d->ep0_mps = 512;
    else
        d->ep0_mps = 8;

    memset(d->devctx, 0, PAGE_SIZE);
    xhci_ctx_slot(d->devctx, speed, port, 1);
    xhci_ctx_ep(d->devctx, 1, d->ep0_mps, EP_TYPE_CONTROL, d->ep0.phys, 0);
    ((u32 *)dcbaap)[slot * 2] = (u32)d->devctx_phys;
    ((u32 *)dcbaap)[slot * 2 + 1] = (u32)(d->devctx_phys >> 32);
    cpu_mfence();

    xhci_input_ctx((1u << 0) | (1u << 1), 0, 0, 0, 1, speed, port,
                   d->ep0_mps, d->ep0.phys, 0, 0, 0, 0, 0, 0);
    cc = xhci_cmd_submit("address-device", (u32)inctx_phys,
                         (u32)(inctx_phys >> 32), 0, TRB_ADDRESS_DEVICE,
                         slot << 24, &slot);
    pr_info("xhci: address-device cc=%u ep0_mps=%u\n", cc, d->ep0_mps);
    if (cc != CC_SUCCESS)
        return -1;

    /* Device descriptor */
    memset(ctrl_buf, 0, PAGE_SIZE);
    cc = xhci_control(d, 0x80, USB_REQ_GET_DESCRIPTOR, 0x0100, 0, 18,
                      ctrl_buf);
    if (cc != CC_SUCCESS && cc != CC_SHORT_PACKET) {
        pr_err("xhci: slot %u get device descriptor cc=%d\n", d->slot, cc);
        return -1;
    }
    maxp = ctrl_buf[7];
    if (speed == 4 && maxp <= 9)
        maxp = 1u << maxp;
    nconfs = ctrl_buf[17];
    if (!nconfs || nconfs > 8)
        nconfs = 1;
    pr_info("xhci: slot %u device descriptor usb=%x.%x class=%x mps0=%u "
            "vid=%x pid=%x configs=%u\n", d->slot, ctrl_buf[3], ctrl_buf[2],
            ctrl_buf[4], maxp, (u32)(ctrl_buf[8] | (ctrl_buf[9] << 8)),
            (u32)(ctrl_buf[10] | (ctrl_buf[11] << 8)), nconfs);
    if (maxp && maxp != d->ep0_mps) {
        pr_warn("xhci: slot %u ep0 mps mismatch (ctx=%u desc=%u)\n", d->slot,
                d->ep0_mps, maxp);
        if (d->ep0.cycle != 1) {
            pr_warn("xhci: slot %u ep0 ring wrapped, keeping mps %u\n",
                    d->slot, d->ep0_mps);
        } else {
            u64 deq = d->ep0.phys +
                (u64)MIN(d->ep0.enq, d->ep0.ntrbs - 1) * 16;

            d->ep0_mps = maxp;
            xhci_input_ctx((1u << 0) | (1u << 1), 0, 0, 0, 1, speed, port,
                           d->ep0_mps, deq, 0, 0, 0, 0, 0, 0);
            cc = xhci_cmd_submit("evaluate-context", (u32)inctx_phys,
                                 (u32)(inctx_phys >> 32), 0,
                                 TRB_EVALUATE_CONTEXT, d->slot << 24, &slot);
            pr_info("xhci: slot %u evaluate-context cc=%u mps=%u\n", d->slot,
                    cc, d->ep0_mps);
            if (cc != CC_SUCCESS)
                return -1;
        }
    }

    /*
     * Some devices expose several configurations: QEMU usb-net, for example,
     * describes RNDIS in configuration 1 and CDC-ECM in configuration 2, so
     * try each until one of the interfaces we understand is found.
     */
    {
        u32 ci;
        u32 best = 0xffffffffu;
        u32 last = 0xffffffffu;
        int best_rank = 99;

        for (ci = 0; ci < nconfs && ci < 3; ci++) {
            if (xhci_fetch_config(d, ci, &total) != 0)
                break;
            pr_info("xhci: slot %u configuration[%u] total=%u\n", d->slot,
                    ci, total);
            last = ci;
            if (xhci_parse_config(d, ctrl_buf, total)) {
                int rank = xhci_kind_rank(d->kind);

                if (rank < best_rank) {
                    best_rank = rank;
                    best = ci;
                }
                if (rank == 0)
                    break;
            } else {
                pr_info("xhci: slot %u configuration[%u] unsupported\n",
                        d->slot, ci);
            }
        }
        if (best == 0xffffffffu) {
            pr_err("xhci: slot %u no supported interface\n", d->slot);
            return -1;
        }
        if (last != best) {
            /* Another configuration was parsed last; restore the winner. */
            if (xhci_fetch_config(d, best, &total) != 0 ||
                !xhci_parse_config(d, ctrl_buf, total)) {
                pr_err("xhci: slot %u configuration[%u] re-read failed\n",
                       d->slot, best);
                return -1;
            }
        }
        pr_info("xhci: slot %u picked configuration[%u] value=%u kind=%s\n",
                d->slot, best, d->config_value, xhci_kind_name(d->kind));
    }

    /* Set Configuration */
    cc = xhci_control(d, 0x00, USB_REQ_SET_CONFIGURATION,
                      (u16)d->config_value, 0, 0, ctrl_buf);
    pr_info("xhci: slot %u set-configuration(%u) cc=%d\n", d->slot,
            d->config_value, cc);
    if (cc != CC_SUCCESS)
        return -1;

    if (d->kind == HID_KIND_HUB) {
        if (xhci_hub_init(d) != 0)
            return -1;
        d->ready = true;
        return 0;
    }

    if (d->kind == HID_KIND_BT) {
        if (xhci_bt_init(d, speed, port, &slot) != 0) {
            pr_err("xhci: slot %u bluetooth init failed\n", d->slot);
            return -1;
        }
        d->ready = true;
        return 0;
    }

    if (d->kind == HID_KIND_ECM || d->kind == HID_KIND_RNDIS) {
        if (xhci_net_init(d, speed, port, &slot) != 0) {
            pr_err("xhci: slot %u usb-net init failed\n", d->slot);
            return -1;
        }
        d->ready = true;
        return 0;
    }

    if (d->kind == HID_KIND_STORAGE) {
        u32 max_dci = d->ep_in_dci > d->ep_out_dci ?
            d->ep_in_dci : d->ep_out_dci;

        xhci_input_ctx((1u << 0) | (1u << d->ep_in_dci) |
                       (1u << d->ep_out_dci), 0, d->config_value, d->iface,
                       max_dci, speed, port, d->ep0_mps, d->ep0.phys,
                       d->ep_in_dci, EP_TYPE_BULK_IN, d->ep_in_mps, 1,
                       d->epin.phys, 1);
        xhci_ctx_ep(inctx + 32, d->ep_out_dci, d->ep_out_mps,
                    EP_TYPE_BULK_OUT, d->epout.phys, 0);
        cc = xhci_cmd_submit("configure-storage", (u32)inctx_phys,
                             (u32)(inctx_phys >> 32), 0,
                             TRB_CONFIGURE_ENDPOINT, d->slot << 24, &slot);
        pr_info("xhci: slot %u configure-storage cc=%u in=%u out=%u\n",
                d->slot, cc, d->ep_in_dci, d->ep_out_dci);
        if (cc != CC_SUCCESS)
            return -1;
        if (xhci_storage_init(d) != 0) {
            pr_err("xhci: slot %u usb-storage init failed\n", d->slot);
            return -1;
        }
        d->ready = true;
        pr_info("xhci: usb-storage ready slot=%u port=%u\n", d->slot,
                d->port);
        return 0;
    }

    /* HID boot protocol and idle rate (0 = report only on change) */
    cc = xhci_control(d, 0x21, USB_REQ_SET_PROTOCOL, 0, (u16)d->iface, 0,
                      ctrl_buf);
    pr_info("xhci: slot %u set-protocol(boot) cc=%d\n", d->slot, cc);
    if (cc != CC_SUCCESS)
        pr_warn("xhci: slot %u boot protocol rejected, continuing\n", d->slot);
    cc = xhci_control(d, 0x21, USB_REQ_SET_IDLE, 0, (u16)d->iface, 0,
                      ctrl_buf);
    pr_info("xhci: slot %u set-idle(0) cc=%d\n", d->slot, cc);

    /*
     * xHCI encodes the interrupt interval as bInterval-1 (an exponent of
     * microframes) for high/super speed endpoints and as bInterval (frames)
     * for full/low speed.
     */
    interval = d->ep_in_interval;
    if (speed >= 3)
        interval = interval ? interval - 1 : 0;
    if (interval > 15)
        interval = 15;

    /* Configure Endpoint: add EP0 + interrupt IN endpoint */
    xhci_input_ctx((1u << 0) | (1u << d->ep_in_dci), 0, d->config_value,
                   d->iface, d->ep_in_dci, speed, port, d->ep0_mps,
                   d->ep0.phys, d->ep_in_dci, EP_TYPE_INT_IN, d->ep_in_mps,
                   interval, d->epin.phys, 1);
    cc = xhci_cmd_submit("configure-endpoint", (u32)inctx_phys,
                         (u32)(inctx_phys >> 32), 0, TRB_CONFIGURE_ENDPOINT,
                         d->slot << 24, &slot);
    pr_info("xhci: slot %u configure-endpoint cc=%u dci=%u\n", d->slot, cc,
            d->ep_in_dci);
    if (cc != CC_SUCCESS)
        return -1;

    d->ready = true;
    if (d->kind == HID_KIND_MOUSE)
        pr_info("xhci: usb-hid mouse ready slot=%u dci=%u mps=%u interval=%u "
                "port=%u\n", d->slot, d->ep_in_dci, d->ep_in_mps,
                d->ep_in_interval, d->port);
    else
        pr_info("xhci: usb-hid keyboard ready slot=%u dci=%u mps=%u "
                "interval=%u port=%u\n", d->slot, d->ep_in_dci, d->ep_in_mps,
                d->ep_in_interval, d->port);
    xhci_hid_arm_all(d);
    return 0;
}

static void xhci_dev_failed(struct xhci_dev *d, u32 port)
{
    if (d->slot)
        xhci_slot_disable_tree(d);
    else
        xhci_dev_release(d);
    if (port >= 1 && port <= XHCI_MAX_PORTS) {
        if (port_fails[port] < 3)
            port_fails[port]++;
        port_retry[port] = 20; /* ~1 s of scans */
    }
}

/* Recover devices whose interrupt-IN endpoint reported an error. */
static void xhci_recovery_scan(void)
{
    for (u32 i = 0; i < XHCI_MAX_DEV; i++) {
        struct xhci_dev *d = &xhci_devs[i];
        u32 port;

        if (!d->used || !d->recover)
            continue;
        port = d->port;
        pr_err("xhci: slot %u recovery: disabling and re-enumerating port "
               "%u\n", d->slot, port);
        xhci_dev_failed(d, port);
    }
}

/*
 * Port scan: handle connect/disconnect change bits and re-enumerate.  Runs
 * periodically on the usbhid worker, so all command traffic stays on one
 * thread.
 */
static void xhci_port_scan(void)
{
    for (u32 n = 1; n <= xhci_ports && n <= XHCI_MAX_PORTS; n++) {
        u32 sc = xhci_port_read(n);
        bool csc = (sc & XHCI_PORT_CSC) != 0;
        struct xhci_dev *d = xhci_dev_by_port(n);

        xhci_hw_clear_changes(n, sc);

        if ((sc & XHCI_PORT_CCS) && !d) {
            struct xhci_dev *nd;
            u32 speed = 0;

            if (port_retry[n]) {
                port_retry[n]--;
                continue;
            }
            if (port_fails[n] >= 3)
                continue;
            nd = xhci_dev_alloc();
            if (!nd) {
                pr_warn("xhci: port %u connected but no free device slot\n",
                        n);
                continue;
            }
            if (xhci_port_reset(n, &speed) != 0) {
                nd->used = false;
                continue;
            }
            nd->parent_slot = 0;
            nd->hub_port = 0;
            pr_info("xhci: port %u connected, enumerating\n", n);
            if (xhci_enumerate(nd, n, speed, 0) != 0) {
                pr_err("xhci: port %u device setup failed, backing off\n", n);
                xhci_dev_failed(nd, n);
            } else {
                port_fails[n] = 0;
                port_retry[n] = 0;
            }
        } else if (!(sc & XHCI_PORT_CCS) && d) {
            pr_info("xhci: port %u disconnected slot=%u kind=%s\n", n,
                    d->slot, xhci_kind_name(d->kind));
            xhci_slot_disable_tree(d);
            if (n <= XHCI_MAX_PORTS) {
                port_fails[n] = 0;
                port_retry[n] = 0;
            }
        } else if (csc && !(sc & XHCI_PORT_CCS)) {
            if (n <= XHCI_MAX_PORTS) {
                port_fails[n] = 0;
                port_retry[n] = 0;
            }
        }
    }
}

static u32 xhci_ready_count(u32 kind)
{
    u32 count = 0;

    for (u32 i = 0; i < XHCI_MAX_DEV; i++) {
        if (xhci_devs[i].used && xhci_devs[i].ready &&
            xhci_devs[i].kind == kind)
            count++;
    }
    return count;
}

static void usbhid_thread(void *arg)
{
    u32 tick = 0;

    (void)arg;
    for (;;) {
        u64 flags = spin_lock_irqsave(&xhci_io_lock);

        usbhid_poll();
        if (++tick % 10 == 0) {
            xhci_recovery_scan();
            xhci_port_scan();
        }
        if (tick % 40 == 0) {
            for (u32 i = 0; i < XHCI_MAX_DEV; i++)
                if (xhci_devs[i].used && xhci_devs[i].ready &&
                    xhci_devs[i].is_hub)
                    xhci_hub_scan(&xhci_devs[i]);
        }
        spin_unlock_irqrestore(&xhci_io_lock, flags);
        sched_sleep_ms(5);
    }
}

static bool xhci_setup_rings(void)
{
    if (!xhci_ring_init(&cmd_ring, "cmd-ring", 64) ||
        !xhci_ring_init(&evt_ring, "evt-ring", 256))
        return false;
    if (!xhci_dma_alloc("erst", &erst, &erst_phys) ||
        !xhci_dma_alloc("dcbaap", &dcbaap, &dcbaap_phys) ||
        !xhci_dma_alloc("inctx", &inctx, &inctx_phys) ||
        !xhci_dma_alloc("ctrl-buf", &ctrl_buf, &ctrl_buf_phys))
        return false;

    for (u32 i = 0; i < XHCI_MAX_DEV; i++) {
        struct xhci_dev *d = &xhci_devs[i];

        if (!xhci_ring_init(&d->ep0, "ep0-ring", 64))
            return false;
        if (!xhci_ring_init(&d->epin, "epin-ring", 64))
            return false;
        if (!xhci_ring_init(&d->epout, "epout-ring", 64))
            return false;
        if (!xhci_dma_alloc("devctx", &d->devctx, &d->devctx_phys) ||
            !xhci_dma_alloc("report-buf", &d->report, &d->report_phys) ||
            !xhci_dma_alloc("bot-buf", &d->bot_buf, &d->bot_buf_phys))
            return false;
        d->used = false;
        d->ready = false;
        d->kind = HID_KIND_NONE;
    }

    /* ERST segment entry: ring base, TRB count, reserved */
    u32 *e = (u32 *)erst;

    e[0] = (u32)evt_ring.phys;
    e[1] = (u32)(evt_ring.phys >> 32);
    e[2] = evt_ring.ntrbs;
    e[3] = 0;
    cpu_mfence();

    pr_info("xhci: rings cmd=%lx evt=%lx erst=%lx dcbaap=%lx inctx=%lx "
            "devices=%u\n", (unsigned long)cmd_ring.phys,
            (unsigned long)evt_ring.phys, (unsigned long)erst_phys,
            (unsigned long)dcbaap_phys, (unsigned long)inctx_phys,
            (u32)XHCI_MAX_DEV);
    return true;
}

int xhci_init(void)
{
    struct pci_dev pci;
    u64 bar;
    u32 caplen;
    u32 hcs1;
    u32 hcc1;
    u32 dboff;
    u32 rtsoff;
    u32 op;
    u32 connected = 0;
    u32 connected_count = 0;

    if (xhci_ready)
        return 0;
    if (pci_find_class_progif(XHCI_CLASS, XHCI_SUBCLASS, XHCI_PROGIF,
                              &pci) != 0) {
        pr_info("xhci: no controller class %02x/%02x prog_if %02x\n",
                XHCI_CLASS, XHCI_SUBCLASS, XHCI_PROGIF);
        return -1;
    }
    pr_info("xhci: found %04x:%04x prog_if=%02x bar0=%x bar1=%x\n",
            pci.vendor, pci.device, pci.prog_if, pci.bar[0], pci.bar[1]);
    bar = pci.bar[0] & ~0xf;
    if (pci.bar[0] & 0x4)
        bar |= (u64)pci.bar[1] << 32;
    if (!bar)
        return -1;
    pci_enable(&pci);
    paging_map_mmio(bar, 0x10000);
    xhci_mmio = (volatile u8 *)__va(bar);
    caplen = xhci_rd(XHCI_CAPLEN) & 0xff;
    hcs1 = xhci_rd(XHCI_HCSPARAMS1);
    hcc1 = xhci_rd(XHCI_HCCPARAMS1);
    dboff = xhci_rd(XHCI_DBOFF) & ~3u;
    rtsoff = xhci_rd(XHCI_RTSOFF) & ~0x1fu;
    xhci_ports = (hcs1 >> 24) & 0xff;
    xhci_slots = hcs1 & 0xff;
    op = caplen;
    xhci_op = op;
    xhci_rt = rtsoff;
    xhci_db = dboff;

    /* Legacy probe output is always kept, even if the extended bring-up
     * below fails. */
    for (u32 n = 1; n <= xhci_ports; n++) {
        u32 port = xhci_rd(op + XHCI_PORTS + (n - 1) * 0x10);

        if (port & XHCI_PORT_CCS) {
            connected |= 1u << (n - 1);
            connected_count++;
        }
    }
    pr_info("xhci: controller %04x:%04x ports=%u slots=%u connected_mask=%x "
            "connected_count=%u\n", pci.vendor, pci.device, xhci_ports,
            xhci_slots, connected, connected_count);
    if (connected_count > xhci_ports)
        pr_info("xhci: invalid port count\n");
    pr_info("xhci: caplen=%x rtsoff=%x dboff=%x hccparams1=%08x\n", caplen,
            rtsoff, dboff, hcc1);

    if (!xhci_ports || !xhci_slots) {
        pr_info("xhci: no usable ports, probe only\n");
        xhci_ready = true;
        return 0;
    }
    if (!xhci_setup_rings()) {
        pr_err("xhci: DMA ring setup failed, probe only\n");
        xhci_ready = true;
        return 0;
    }
    if (xhci_hw_reset() != 0) {
        pr_err("xhci: controller reset failed, probe only\n");
        xhci_ready = true;
        return 0;
    }

    u32 max_slots = xhci_slots;

    if (max_slots > 64)
        max_slots = 64;
    xhci_wr(op + XHCI_CONFIG, max_slots);
    xhci_wr64(op + XHCI_DCBAAP, dcbaap_phys);
    xhci_wr64(op + XHCI_CRCR, cmd_ring.phys | 1u); /* RCS = 1 */
    xhci_wr(xhci_rt + XHCI_ERSTSZ, 1);
    xhci_wr64(xhci_rt + XHCI_ERSTBA, erst_phys);
    xhci_wr64(xhci_rt + XHCI_ERDP, evt_ring.phys | ERDP_EHB);
    cpu_mfence();

    pr_info("xhci: regs config=%x dcbaap=%lx crcr=%lx erstsz=%x erstba=%lx "
            "erdp=%lx\n", xhci_rd(op + XHCI_CONFIG),
            (unsigned long)xhci_rd64(op + XHCI_DCBAAP),
            (unsigned long)xhci_rd64(op + XHCI_CRCR),
            xhci_rd(xhci_rt + XHCI_ERSTSZ),
            (unsigned long)xhci_rd64(xhci_rt + XHCI_ERSTBA),
            (unsigned long)xhci_rd64(xhci_rt + XHCI_ERDP));

    xhci_wr(op + XHCI_USBCMD, xhci_rd(op + XHCI_USBCMD) | XHCI_CMD_RUN);
    for (u32 i = 0; i < 200000; i++) {
        if (!(xhci_rd(op + XHCI_USBSTS) & XHCI_STS_HALT))
            break;
        xhci_spin(20);
    }
    if (xhci_rd(op + XHCI_USBSTS) & XHCI_STS_HALT) {
        pr_err("xhci: controller did not start\n");
        xhci_ready = true;
        return 0;
    }

    /*
     * No-Op (TRB type 8) is not implemented by QEMU's xHCI model (it returns
     * CC_TRB_ERROR), so the first real command is Enable Slot instead.
     */
    xhci_started = true;
    for (u32 n = 1; n <= xhci_ports; n++) {
        u32 sc = xhci_port_read(n);

        if (!(sc & XHCI_PORT_PP))
            xhci_port_write(n, sc | XHCI_PORT_PP);
    }
    for (u32 n = 1; n <= xhci_ports && n <= XHCI_MAX_PORTS; n++) {
        u32 sc = xhci_port_read(n);
        u32 speed = 0;
        struct xhci_dev *d;

        if (!(sc & XHCI_PORT_CCS))
            continue;
        d = xhci_dev_alloc();
        if (!d)
            break;
        if (xhci_port_reset(n, &speed) != 0)
            continue;
        d->parent_slot = 0;
        d->hub_port = 0;
        if (xhci_enumerate(d, n, speed, 0) != 0) {
            pr_err("xhci: port %u device setup failed\n", n);
            xhci_dev_failed(d, n);
        }
    }

    if (xhci_ready_count(HID_KIND_KEYBOARD) + xhci_ready_count(HID_KIND_MOUSE)
        == 0)
        pr_info("xhci: no HID device yet, hotplug enabled\n");
    else
        pr_info("xhci: usb-hid ready keyboard=%u mouse=%u\n",
                xhci_ready_count(HID_KIND_KEYBOARD),
                xhci_ready_count(HID_KIND_MOUSE));
    if (!kthread_create("usbhid", usbhid_thread, NULL))
        pr_err("xhci: usbhid thread create failed\n");
    xhci_ready = true;
    return 0;
}
