/* SPDX-License-Identifier: Apache-2.0 */
/*
 * FREAX VirtIO GPU DRM render node (VirGL 3D).
 *
 * Exposes /dev/dri/renderD128 to FINUX/Linux userspace and translates the
 * virtgpu DRM ioctls used by Mesa's virgl driver into VirtIO GPU control
 * queue commands. Resources are backed by page-granular ramfs shared memory
 * files so userspace mmap and the host device see the same physical pages.
 */
#include "gpu_internal.h"

#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>
#include <freax/fs.h>
#include <freax/mm.h>
#include <freax/mm_types.h>
#include <freax/sched.h>
#include <freax/spinlock.h>
#include <freax/time.h>
#include <uapi/freax/syscall.h>
#include <asm/pgtable.h>

#define DRM_IOCTL_TYPE_CHAR 'd'
#define DRM_IOCTL_NR(cmd) ((cmd) & 0xffu)

#define DRM_NR_VERSION          0x00
#define DRM_NR_GEM_CLOSE        0x09
#define DRM_NR_GET_CAP          0x0c
#define DRM_NR_SET_CLIENT_CAP   0x0d
#define DRM_NR_PRIME_HANDLE     0x2d
#define DRM_NR_PRIME_FD         0x2e

#define VIRTGPU_NR_MAP          0x41
#define VIRTGPU_NR_EXECBUFFER   0x42
#define VIRTGPU_NR_GETPARAM     0x43
#define VIRTGPU_NR_RES_CREATE   0x44
#define VIRTGPU_NR_RES_INFO     0x45
#define VIRTGPU_NR_TRANS_FROM   0x46
#define VIRTGPU_NR_TRANS_TO     0x47
#define VIRTGPU_NR_WAIT         0x48
#define VIRTGPU_NR_GET_CAPS     0x49
#define VIRTGPU_NR_RES_BLOB     0x4a
#define VIRTGPU_NR_CTX_INIT     0x4b

#define VGPU_RESP_OK_NODATA     0x1100
#define VGPU_RESP_OK_CAPSET     0x1103

#define VGPU_CMD_RESOURCE_UNREF         0x0102
#define VGPU_CMD_GET_CAPSET             0x0109
#define VGPU_CMD_CTX_CREATE             0x0200
#define VGPU_CMD_CTX_ATTACH_RESOURCE    0x0202
#define VGPU_CMD_CTX_DETACH_RESOURCE    0x0203
#define VGPU_CMD_RESOURCE_CREATE_3D     0x0204
#define VGPU_CMD_TRANSFER_TO_HOST_3D    0x0205
#define VGPU_CMD_TRANSFER_FROM_HOST_3D  0x0206
#define VGPU_CMD_SUBMIT_3D              0x0207

#define VGPU_CTX_ID            1u
#define VGPU_HANDLE_BASE       100u
#define VGPU_MAX_RES           16384u
#define VGPU_RES_BUCKETS       32768u
#define VGPU_MAX_RES_BYTES     (256u * 1024u * 1024u)
#define VGPU_CAPSET_BUF        65536u

static const u8 vgpu_format_bpp[486] = {
    4, 4, 4, 4, 4, 2, 2, 2, 4, 1, 1, 1, 1, 2, 4, 4,
    2, 4, 4, 4, 4, 4, 4, 1, 8, 16, 24, 32, 4, 8, 12, 16,
    4, 8, 12, 16, 4, 8, 12, 16, 4, 8, 12, 16, 4, 8, 12, 16,
    2, 4, 8, 8, 2, 4, 8, 8, 2, 4, 8, 8, 2, 4, 8, 8,
    1, 2, 3, 4, 4, 1, 2, 3, 4, 4, 1, 2, 3, 4, 4, 4,
    4, 4, 1, 2, 3, 4, 4, 4, 8, 12, 16, 2, 4, 8, 8, 1,
    1, 3, 4, 4, 4, 4, 4, 4, 4, 1, 1, 2, 2, 1, 1, 2,
    2, 4, 4, 4, 4, 4, 4, 4, 2, 4, 2, 4, 4, 4, 4, 1,
    4, 4, 1, 4, 4, 2, 4, 2, 3, 1, 8, 1, 2, 2, 2, 1,
    1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 1, 1, 2, 2, 4, 4, 4, 4,
    4, 1, 2, 3, 4, 1, 2, 3, 4, 2, 4, 8, 8, 2, 4, 8,
    8, 4, 8, 12, 16, 4, 8, 12, 16, 1, 1, 1, 1, 1, 1, 1,
    1, 2, 2, 2, 2, 2, 2, 2, 2, 4, 4, 4, 4, 4, 4, 4,
    4, 4, 1, 4, 4, 4, 4, 4, 4, 4, 8, 8, 8, 8, 8, 16,
    16, 16, 2, 4, 4, 4, 8, 2, 2, 4, 4, 8, 8, 4, 2, 4,
    4, 4, 4, 4, 4, 4, 4, 2, 2, 4, 4, 4, 4, 1, 1, 1,
    2, 2, 1, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 4, 4, 4, 4, 2, 1, 2, 3, 2, 4, 3, 1, 2,
    2, 2, 4, 4, 4, 4, 4, 4, 2, 4, 2, 2, 2, 2, 4, 4,
    4, 4, 2, 2, 2, 4, 4, 4, 4, 4, 4, 4, 2, 2, 2, 2,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    4, 4, 4, 1, 4, 4, 4, 1, 2, 2, 2, 4, 4, 4, 4, 4,
    4, 3, 3, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4, 4, 4, 3,
    3, 2, 1, 4, 4, 1, 2, 2, 2, 2, 2, 2, 32, 32, 24, 24,
    16, 16, 8, 8, 3, 3, 4, 3, 3, 3, 4, 2, 2, 1, 4, 4,
    4, 4, 4, 4, 4, 3, 2, 4, 1, 4, 2, 4, 4, 4, 4, 4,
    8, 8, 2, 4, 2, 4, 3, 3, 3, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 4, 4, 3, 4, 3, 3, 3, 2, 2,
    2, 3, 4, 4, 4, 4,
};

static u32 vgpu_res_bpp(u32 format)
{
    if (format < sizeof(vgpu_format_bpp))
        return vgpu_format_bpp[format] ? vgpu_format_bpp[format] : 4;
    return 4;
}

/* Wire structures (VirtIO GPU protocol, little-endian x86_64). */
struct vhdr {
    u32 type;
    u32 flags;
    u64 fence;
    u32 ctx_id;
    u32 padding;
} __attribute__((packed));

struct vctx_create {
    struct vhdr h;
    u32 nlen;
    u32 context_init;
    char name[64];
} __attribute__((packed));

struct vres_cmd {
    struct vhdr h;
    u32 resource_id;
    u32 padding;
} __attribute__((packed));

struct vcreate3d {
    struct vhdr h;
    u32 resource_id;
    u32 target;
    u32 format;
    u32 bind;
    u32 width;
    u32 height;
    u32 depth;
    u32 array_size;
    u32 last_level;
    u32 nr_samples;
    u32 flags;
    u32 padding;
} __attribute__((packed));

struct vbox {
    u32 x, y, z, w, h, d;
} __attribute__((packed));

struct vtransfer3d {
    struct vhdr h;
    struct vbox box;
    u64 offset;
    u32 resource_id;
    u32 level;
    u32 stride;
    u32 layer_stride;
} __attribute__((packed));

struct vsubmit3d {
    struct vhdr h;
    u32 size;
    u32 padding;
} __attribute__((packed));

struct vget_capset {
    struct vhdr h;
    u32 capset_id;
    u32 capset_version;
} __attribute__((packed));

struct vmem_entry {
    u64 address;
    u32 length;
    u32 padding;
} __attribute__((packed));

/* Linux DRM UAPI (64-bit) structures used by Mesa/libdrm. */
struct drm_version_u {
    int major;
    int minor;
    int patch;
    int pad;
    u64 name_len;
    u64 name;
    u64 date_len;
    u64 date;
    u64 desc_len;
    u64 desc;
};

struct drm_get_cap_u {
    u64 capability;
    u64 value;
};

struct drm_set_client_cap_u {
    u64 capability;
    u64 value;
};

struct drm_gem_close_u {
    u32 handle;
    u32 pad;
};

struct virtgpu_map_u {
    u64 offset;
    u32 handle;
    u32 pad;
};

struct virtgpu_getparam_u {
    u64 param;
    u64 value;
};

struct virtgpu_res_create_u {
    u32 target;
    u32 format;
    u32 bind;
    u32 width;
    u32 height;
    u32 depth;
    u32 array_size;
    u32 last_level;
    u32 nr_samples;
    u32 flags;
    u32 bo_handle;
    u32 res_handle;
    u32 size;
    u32 stride;
};

struct virtgpu_res_info_u {
    u32 bo_handle;
    u32 res_handle;
    u32 size;
    u32 blob_mem;
};

struct virtgpu_3d_box_u {
    u32 x, y, z, w, h, d;
};

struct virtgpu_transfer_u {
    u32 bo_handle;
    struct virtgpu_3d_box_u box;
    u32 level;
    u32 offset;
    u32 stride;
    u32 layer_stride;
};

struct virtgpu_wait_u {
    u32 handle;
    u32 flags;
};

struct virtgpu_get_caps_u {
    u32 capset_id;
    u32 capset_ver;
    u64 addr;
    u32 size;
    u32 pad;
};

struct virtgpu_execbuffer_u {
    u32 flags;
    u32 size;
    u64 command;
    u64 bo_handles;
    u32 num_bo_handles;
    s32 fence_fd;
    u32 ring_idx;
    u32 syncobj_stride;
    u32 num_in_syncobjs;
    u32 num_out_syncobjs;
    u64 in_syncobjs;
    u64 out_syncobjs;
};

struct virtgpu_ctx_param_u {
    u64 param;
    u64 value;
};

struct virtgpu_ctx_init_u {
    u32 num_params;
    u32 pad;
    u64 params;
};

struct vgpu_res {
    bool used;
    u32 handle;
    u32 res_id;
    u32 size;
    u32 width;
    u32 height;
    char path[64];
    struct ramfs_inode *inode;
    u16 hash_next;
    u32 target;
    u32 format;
    u32 bind;
    u32 depth;
    u32 array_size;
    u32 last_level;
    u32 nr_samples;
    u32 flags;
    u32 pending_seq;
};

static struct vgpu_res res_table[VGPU_MAX_RES];
static u16 res_buckets[VGPU_RES_BUCKETS];
#define VGPU_RES_POOL 512u
static u16 res_pool[VGPU_RES_POOL];
static u32 res_pool_count;
static u32 next_handle = VGPU_HANDLE_BASE;
static bool ctx_created;
static bool ctx_capset_id_set;
static u32 ctx_capset_id = 1;
static u8 capset_cache[VGPU_CAPSET_BUF];
static u32 capset_cache_id;
static u32 capset_cache_ver;
static u32 capset_cache_len;
static bool capset_cache_valid;
static struct spinlock drm_lock = SPINLOCK_INITIALIZER("vgpu-drm");
static u32 res_bucket(u32 id)
{
    return (id * 2654435761u) & (VGPU_RES_BUCKETS - 1);
}

static struct vgpu_res *res_lookup(u32 id)
{
    u32 b;
    u16 idx;

    if (!id)
        return NULL;
    b = res_bucket(id);
    idx = res_buckets[b];
    while (idx) {
        struct vgpu_res *r = &res_table[idx - 1];

        if (r->used && (r->handle == id || r->res_id == id))
            return r;
        idx = r->hash_next;
    }
    return NULL;
}

static void res_hash_insert(struct vgpu_res *r)
{
    u32 b = res_bucket(r->handle);
    u32 i = (u32)(r - res_table);

    r->hash_next = res_buckets[b];
    res_buckets[b] = (u16)(i + 1);
}

static void res_hash_remove(struct vgpu_res *r)
{
    u32 b = res_bucket(r->handle);
    u16 *link = &res_buckets[b];
    u32 want = (u32)(r - res_table) + 1;

    while (*link) {
        if (*link == want) {
            *link = r->hash_next;
            r->hash_next = 0;
            return;
        }
        link = &res_table[*link - 1].hash_next;
    }
}

static struct vgpu_res *res_alloc_slot(void)
{
    for (u32 i = 0; i < VGPU_MAX_RES; i++) {
        if (!res_table[i].used && !res_table[i].handle)
            return &res_table[i];
    }
    return NULL;
}

static int ensure_context(void)
{
    struct vctx_create c;

    if (ctx_created)
        return 0;
    memset(&c, 0, sizeof(c));
    c.h.type = VGPU_CMD_CTX_CREATE;
    c.h.ctx_id = VGPU_CTX_ID;
    c.nlen = 10;
    c.context_init = ctx_capset_id_set ? ctx_capset_id : 1;
    memcpy(c.name, "Freax-Mesa", 10);
    int ret = vgpu3d_submit(&c, sizeof(c), VGPU_RESP_OK_NODATA, NULL, 0, NULL);
    if (ret == 0)
        ctx_created = true;
    return ret;
}

static void res_send_unref(u32 res_id)
{
    struct vres_cmd detach, unref;
    const void *reqs[2];
    u32 lens[2];

    if (!res_id)
        return;
    memset(&detach, 0, sizeof(detach));
    detach.h.ctx_id = VGPU_CTX_ID;
    detach.h.type = VGPU_CMD_CTX_DETACH_RESOURCE;
    detach.resource_id = res_id;
    memset(&unref, 0, sizeof(unref));
    unref.h.type = VGPU_CMD_RESOURCE_UNREF;
    unref.resource_id = res_id;
    reqs[0] = &detach;
    lens[0] = sizeof(detach);
    reqs[1] = &unref;
    lens[1] = sizeof(unref);
    (void)vgpu3d_submit_batch(reqs, lens, 2, VGPU_RESP_OK_NODATA);
}

static void res_release(struct vgpu_res *r)
{
    if (!r || !r->used)
        return;
    res_send_unref(r->res_id);
    if (r->path[0]) {
        (void)fs_unlink(r->path);
        r->path[0] = 0;
    }
    if (r->inode) {
        ramfs_put(r->inode);
        r->inode = NULL;
    }
    res_hash_remove(r);
    memset(r, 0, sizeof(*r));
}

static bool res_layout_match(const struct vgpu_res *r, u32 target, u32 format,
                             u32 bind, u32 width, u32 height, u32 depth,
                             u32 array_size, u32 last_level, u32 nr_samples,
                             u32 flags, u32 size, u32 completed)
{
    return r->used == false && r->inode && r->size == size &&
           r->pending_seq <= completed &&
           r->width == width && r->height == height && r->target == target &&
           r->format == format && r->bind == bind && r->depth == depth &&
           r->array_size == array_size && r->last_level == last_level &&
           r->nr_samples == nr_samples && r->flags == flags;
}

static struct vgpu_res *res_pool_take(u32 target, u32 format, u32 bind,
                                      u32 width, u32 height, u32 depth,
                                      u32 array_size, u32 last_level,
                                      u32 nr_samples, u32 flags, u32 size)
{
    u32 completed = vgpu3d_poll_completed();

    for (u32 i = 0; i < res_pool_count; i++) {
        struct vgpu_res *r = &res_table[res_pool[i]];

        if (!res_layout_match(r, target, format, bind, width, height, depth,
                              array_size, last_level, nr_samples, flags,
                              size, completed))
            continue;
        for (u32 j = i + 1; j < res_pool_count; j++)
            res_pool[j - 1] = res_pool[j];
        res_pool_count--;
        for (u32 p = 0; p < (u32)(size / PAGE_SIZE); p++) {
            struct page *pg = ramfs_inode_shm_page(r->inode, p);

            if (pg) {
                memset(page_address(pg), 0, PAGE_SIZE);
                put_page(pg);
            }
        }
        return r;
    }
    return NULL;
}

static void res_pool_add(struct vgpu_res *r)
{
    if (res_pool_count >= VGPU_RES_POOL) {
        struct vgpu_res *old = &res_table[res_pool[0]];

        if (old->pending_seq > vgpu3d_poll_completed())
            (void)vgpu3d_wait_async(5000);
        for (u32 j = 1; j < res_pool_count; j++)
            res_pool[j - 1] = res_pool[j];
        res_pool_count--;
        res_release(old);
    }
    res_hash_remove(r);
    r->used = false;
    res_pool[res_pool_count++] = (u16)(r - res_table);
}

static int cmd_version(unsigned long arg)
{
    struct drm_version_u v;
    static const char name[] = "virtio_gpu";
    static const char date[] = "20270101";
    static const char desc[] = "Freax VirtIO GPU VirGL render node";
    u64 nlen = strlen(name) + 1;
    u64 dlen = strlen(date) + 1;
    u64 slen = strlen(desc) + 1;

    if (copy_from_user(&v, (const void *)(uintptr_t)arg, sizeof(v)) != 0)
        return -EFAULT;
    if (v.name) {
        u64 n = v.name_len < nlen ? v.name_len : nlen;
        if (n && copy_to_user((void *)(uintptr_t)v.name, name, (usize)n) != 0)
            return -EFAULT;
    }
    if (v.date) {
        u64 n = v.date_len < dlen ? v.date_len : dlen;
        if (n && copy_to_user((void *)(uintptr_t)v.date, date, (usize)n) != 0)
            return -EFAULT;
    }
    if (v.desc) {
        u64 n = v.desc_len < slen ? v.desc_len : slen;
        if (n && copy_to_user((void *)(uintptr_t)v.desc, desc, (usize)n) != 0)
            return -EFAULT;
    }
    v.major = 0;
    v.minor = 0;
    v.patch = 1;
    v.name_len = nlen;
    v.date_len = dlen;
    v.desc_len = slen;
    if (copy_to_user((void *)(uintptr_t)arg, &v, sizeof(v)) != 0)
        return -EFAULT;
    return 0;
}

static int cmd_get_cap(unsigned long arg)
{
    struct drm_get_cap_u c;
    u64 val = 0;

    if (copy_from_user(&c, (const void *)(uintptr_t)arg, sizeof(c)) != 0)
        return -EFAULT;
    switch (c.capability) {
    case 0x1: /* DRM_CAP_DUMB_BUFFER */
    case 0x6: /* DRM_CAP_TIMESTAMP_MONOTONIC */
        val = 1;
        break;
    case 0x3: /* DRM_CAP_DUMB_PREFERRED_DEPTH */
        val = 24;
        break;
    case 0x5: /* DRM_CAP_PRIME */
        val = 3;
        break;
    default:
        val = 0;
        break;
    }
    c.value = val;
    if (copy_to_user((void *)(uintptr_t)arg, &c, sizeof(c)) != 0)
        return -EFAULT;
    return 0;
}

static int cmd_set_client_cap(unsigned long arg)
{
    struct drm_set_client_cap_u c;

    if (copy_from_user(&c, (const void *)(uintptr_t)arg, sizeof(c)) != 0)
        return -EFAULT;
    return 0;
}

static int cmd_getparam(unsigned long arg)
{
    struct virtgpu_getparam_u p;
    int value;

    if (copy_from_user(&p, (const void *)(uintptr_t)arg, sizeof(p)) != 0)
        return -EFAULT;
    switch (p.param) {
    case 1: /* VIRTGPU_PARAM_3D_FEATURES */
        value = vgpu3d_available() ? 1 : 0;
        break;
    case 2: /* CAPSET_QUERY_FIX */
        value = 1;
        break;
    case 3: /* RESOURCE_BLOB */
    case 4: /* HOST_VISIBLE */
        value = 0;
        break;
    case 5: /* CROSS_DEVICE */
        value = 0;
        break;
    case 6: /* CONTEXT_INIT */
        value = 1;
        break;
    case 7: /* SUPPORTED_CAPSET_IDs */
        value = 1 << 1; /* VirGL capset 1 */
        break;
    case 8: /* EXPLICIT_DEBUG_NAME */
        value = 1;
        break;
    default:
        return -EINVAL;
    }
    if (copy_to_user((void *)(uintptr_t)p.value, &value, sizeof(value)) != 0)
        return -EFAULT;
    return 0;
}

static int cmd_ctx_init(unsigned long arg)
{
    struct virtgpu_ctx_init_u ci;
    struct virtgpu_ctx_param_u params[4];

    if (copy_from_user(&ci, (const void *)(uintptr_t)arg, sizeof(ci)) != 0)
        return -EFAULT;
    if (ci.num_params > 4)
        return -EINVAL;
    memset(params, 0, sizeof(params));
    if (ci.num_params) {
        if (copy_from_user(params, (const void *)(uintptr_t)ci.params,
                           ci.num_params * sizeof(params[0])) != 0)
            return -EFAULT;
    }
    for (u32 i = 0; i < ci.num_params; i++) {
        u64 param = params[i].param;
        u64 value = params[i].value;

        if (param == 1) { /* CAPSET_ID */
            if (value < 1 || value > 6)
                return -EINVAL;
            ctx_capset_id = (u32)value;
            ctx_capset_id_set = true;
        } else if (param == 2) { /* NUM_RINGS */
            if (value > 16)
                return -EINVAL;
        } else if (param == 3) { /* POLL_RINGS_MASK */
            /* accepted, polling not implemented */
        } else if (param == 4) { /* DEBUG_NAME */
            /* accepted and ignored */
        } else {
            return -EINVAL;
        }
    }
    int ret = ensure_context();

    if (ret == -EIO && ctx_created)
        ret = 0;
    return ret;
}

static int cmd_res_create(unsigned long arg)
{
    struct virtgpu_res_create_u rc;

    struct vgpu_res *slot;
    struct vgpu_res *r;
    struct vcreate3d cr;
    struct vmem_entry *entries;
    u8 *buf;
    u64 size;
    u32 handle, res_id, pages;
    int fd, ret;

    if (copy_from_user(&rc, (const void *)(uintptr_t)arg, sizeof(rc)) != 0)
        return -EFAULT;
    if (!vgpu3d_available())
        return -ENODEV;
    if (!rc.width || !rc.height)
        return -EINVAL;
    if (rc.bo_handle)
        return -EINVAL;
    {
        u64 calc = 0;
        u64 w = rc.width, h = rc.height;
        u64 d = rc.depth ? rc.depth : 1;
        u64 arr = rc.array_size ? rc.array_size : 1;
        u32 bpp = vgpu_res_bpp(rc.format);
        u32 levels = rc.last_level + 1;

        if (levels > 16)
            levels = 16;
        for (u32 l = 0; l < levels; l++) {
            u64 layer = w * h * d * arr * bpp;

            if (layer > VGPU_MAX_RES_BYTES ||
                calc > VGPU_MAX_RES_BYTES - layer) {
                calc = VGPU_MAX_RES_BYTES + 1;
                break;
            }
            calc += layer;
            w = w > 1 ? (w + 1) / 2 : 1;
            h = h > 1 ? (h + 1) / 2 : 1;
            if (d > 1)
                d = (d + 1) / 2;
        }
        if (rc.nr_samples > 1 && calc <= VGPU_MAX_RES_BYTES)
            calc *= rc.nr_samples;
        size = calc;
        if (rc.size > size)
            size = rc.size;
    }
    if (!size)
        size = PAGE_SIZE;
    if (size > VGPU_MAX_RES_BYTES)
        return -ENOMEM;
    size = (size + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    if (size > VGPU_MAX_RES_BYTES)
        return -ENOMEM;
    pages = (u32)(size / PAGE_SIZE);
    if (32u + pages * sizeof(struct vmem_entry) > vgpu3d_max_request())
        return -E2BIG;

    u64 __irq = spin_lock_irqsave(&drm_lock);
    slot = res_pool_take(rc.target, rc.format, rc.bind, rc.width, rc.height,
                         rc.depth ? rc.depth : 1,
                         rc.array_size ? rc.array_size : 1, rc.last_level,
                         rc.nr_samples, rc.flags, (u32)size);
    if (slot) {
        slot->used = true;
        slot->pending_seq = 0;
        res_hash_insert(slot);
        handle = slot->handle;
        res_id = slot->res_id;
        spin_unlock_irqrestore(&drm_lock, __irq);
        rc.bo_handle = handle;
        rc.res_handle = res_id;
        if (copy_to_user((void *)(uintptr_t)arg, &rc, sizeof(rc)) != 0)
            return -EFAULT;
        return 0;
    }
    slot = res_alloc_slot();
    if (!slot) {
        spin_unlock_irqrestore(&drm_lock, __irq);
        return -ENOMEM;
    }
    r = slot;
    memset(r, 0, sizeof(*r));
    handle = next_handle++;
    if (handle < VGPU_HANDLE_BASE)
        handle = next_handle++;
    res_id = handle;
    snprintf(r->path, sizeof(r->path), "/tmp/.vgpu-%u", (unsigned)handle);
    ret = ensure_context();
    if (ret != 0) {
        spin_unlock_irqrestore(&drm_lock, __irq);
        return ret;
    }
    fd = fs_open(r->path, FS_O_CREAT | FS_O_RDWR | FS_O_TRUNC);
    if (fd < 0) {
        spin_unlock_irqrestore(&drm_lock, __irq);
        return fd;
    }
    ret = fs_fd_truncate(fd, (usize)size);
    fs_close(fd);
    if (ret != 0) {
        (void)fs_unlink(r->path);
        spin_unlock_irqrestore(&drm_lock, __irq);
        return ret;
    }
    r->inode = ramfs_resolve(r->path);
    if (!r->inode) {
        (void)fs_unlink(r->path);
        spin_unlock_irqrestore(&drm_lock, __irq);
        return -ENOMEM;
    }
    r->handle = handle;
    r->res_id = res_id;
    r->size = (u32)size;
    r->width = rc.width;
    r->height = rc.height;
    r->target = rc.target;
    r->format = rc.format;
    r->bind = rc.bind;
    r->depth = rc.depth ? rc.depth : 1;
    r->array_size = rc.array_size ? rc.array_size : 1;
    r->last_level = rc.last_level;
    r->nr_samples = rc.nr_samples;
    r->flags = rc.flags;

    memset(&cr, 0, sizeof(cr));
    cr.h.type = VGPU_CMD_RESOURCE_CREATE_3D;
    cr.resource_id = res_id;
    cr.target = rc.target;
    cr.format = rc.format;
    cr.bind = rc.bind;
    cr.width = rc.width;
    cr.height = rc.height;
    cr.depth = rc.depth ? rc.depth : 1;
    cr.array_size = rc.array_size ? rc.array_size : 1;
    cr.last_level = rc.last_level;
    cr.nr_samples = rc.nr_samples;
    cr.flags = rc.flags;

    {
        static u8 attach_scratch[65536];
        bool attach_heap = false;
        u32 attach_len = 32u + pages * sizeof(struct vmem_entry);
        struct vres_cmd attach_ctx;

        if (attach_len <= sizeof(attach_scratch)) {
            buf = attach_scratch;
        } else {
            buf = vmalloc(attach_len);
            attach_heap = true;
        }
        if (!buf) {
            (void)fs_unlink(r->path);
            ramfs_put(r->inode);
            memset(r, 0, sizeof(*r));
            spin_unlock_irqrestore(&drm_lock, __irq);
            return -ENOMEM;
        }
        memset(buf, 0, 32);
        {
            struct vhdr *h = (struct vhdr *)buf;
            u32 *idp = (u32 *)(buf + sizeof(struct vhdr));
            u32 *nrp = (u32 *)(buf + sizeof(struct vhdr) + 4);

            h->type = 0x0106; /* RESOURCE_ATTACH_BACKING */
            *idp = res_id;
            *nrp = pages;
        }
        entries = (struct vmem_entry *)(buf + 32);
        {
            u32 nentries = 0;

            for (u32 i = 0; i < pages; i++) {
                struct page *pg;
                u64 pa;

                pg = ramfs_inode_shm_page(r->inode, i);
                if (!pg) {
                    if (attach_heap)
                        vfree(buf);
                    res_send_unref(res_id);
                    ramfs_put(r->inode);
                    memset(r, 0, sizeof(*r));
                    (void)fs_unlink(r->path);
                    spin_unlock_irqrestore(&drm_lock, __irq);
                    return -ENOMEM;
                }
                pa = __pa(page_address(pg));
                put_page(pg);
                if (nentries &&
                    entries[nentries - 1].address +
                            entries[nentries - 1].length == pa &&
                    entries[nentries - 1].length <= 0xfffff000u) {
                    entries[nentries - 1].length += PAGE_SIZE;
                } else {
                    if (nentries >= 16384u) {
                        if (attach_heap)
                            vfree(buf);
                        res_send_unref(res_id);
                        ramfs_put(r->inode);
                        memset(r, 0, sizeof(*r));
                        (void)fs_unlink(r->path);
                        spin_unlock_irqrestore(&drm_lock, __irq);
                        return -E2BIG;
                    }
                    entries[nentries].address = pa;
                    entries[nentries].length = PAGE_SIZE;
                    entries[nentries].padding = 0;
                    nentries++;
                }
            }
            ((u32 *)(buf + sizeof(struct vhdr) + 4))[0] = nentries;
            attach_len = 32u + nentries * sizeof(struct vmem_entry);
        }
        memset(&attach_ctx, 0, sizeof(attach_ctx));
        attach_ctx.h.type = VGPU_CMD_CTX_ATTACH_RESOURCE;
        attach_ctx.h.ctx_id = VGPU_CTX_ID;
        attach_ctx.resource_id = res_id;
        {
            const void *reqs[3] = { &cr, buf, &attach_ctx };
            u32 lens[3] = { sizeof(cr), attach_len, sizeof(attach_ctx) };

            ret = vgpu3d_submit_batch(reqs, lens, 3,
                                      VGPU_RESP_OK_NODATA);
        }
        if (attach_heap)
            vfree(buf);
        if (ret != 0) {
            res_send_unref(res_id);
            ramfs_put(r->inode);
            memset(r, 0, sizeof(*r));
            (void)fs_unlink(r->path);
            spin_unlock_irqrestore(&drm_lock, __irq);
            return ret;
        }
    }
    r->used = true;
    res_hash_insert(r);
    spin_unlock_irqrestore(&drm_lock, __irq);

    rc.bo_handle = handle;
    rc.res_handle = res_id;
    if (copy_to_user((void *)(uintptr_t)arg, &rc, sizeof(rc)) != 0)
        return -EFAULT;
    return 0;
}

static int cmd_res_info(unsigned long arg)
{
    struct virtgpu_res_info_u ri;

    struct vgpu_res *r;

    if (copy_from_user(&ri, (const void *)(uintptr_t)arg, sizeof(ri)) != 0)
        return -EFAULT;
    u64 __irq = spin_lock_irqsave(&drm_lock);
    r = res_lookup(ri.bo_handle ? ri.bo_handle : ri.res_handle);
    if (!r) {
        spin_unlock_irqrestore(&drm_lock, __irq);
        return -ENOENT;
    }
    ri.bo_handle = r->handle;
    ri.res_handle = r->res_id;
    ri.size = r->size;
    ri.blob_mem = 0;
    spin_unlock_irqrestore(&drm_lock, __irq);
    if (copy_to_user((void *)(uintptr_t)arg, &ri, sizeof(ri)) != 0)
        return -EFAULT;
    return 0;
}

static int cmd_map(unsigned long arg)
{
    struct virtgpu_map_u m;
    struct vgpu_res *r;

    if (copy_from_user(&m, (const void *)(uintptr_t)arg, sizeof(m)) != 0)
        return -EFAULT;
    u64 __irq = spin_lock_irqsave(&drm_lock);
    r = res_lookup(m.handle);
    if (!r) {
        spin_unlock_irqrestore(&drm_lock, __irq);
        return -ENOENT;
    }
    m.offset = (u64)r->handle << PAGE_SHIFT;
    spin_unlock_irqrestore(&drm_lock, __irq);
    if (copy_to_user((void *)(uintptr_t)arg, &m, sizeof(m)) != 0)
        return -EFAULT;
    return 0;
}

static int cmd_transfer(unsigned long arg, bool to_host)
{
    struct virtgpu_transfer_u t;

    struct vgpu_res *r;
    struct vtransfer3d tr;
    int ret;

    if (copy_from_user(&t, (const void *)(uintptr_t)arg, sizeof(t)) != 0)
        return -EFAULT;
    u64 __irq = spin_lock_irqsave(&drm_lock);
    r = res_lookup(t.bo_handle);
    if (!r) {
        spin_unlock_irqrestore(&drm_lock, __irq);
        return -ENOENT;
    }
    memset(&tr, 0, sizeof(tr));
    tr.h.type = to_host ? VGPU_CMD_TRANSFER_TO_HOST_3D
                        : VGPU_CMD_TRANSFER_FROM_HOST_3D;
    tr.h.ctx_id = VGPU_CTX_ID;
    tr.box.x = t.box.x;
    tr.box.y = t.box.y;
    tr.box.z = t.box.z;
    tr.box.w = t.box.w;
    tr.box.h = t.box.h;
    tr.box.d = t.box.d ? t.box.d : 1;
    tr.offset = t.offset;
    tr.resource_id = r->res_id;
    tr.level = t.level;
    tr.stride = t.stride;
    tr.layer_stride = t.layer_stride;
    ret = vgpu3d_submit(&tr, sizeof(tr), VGPU_RESP_OK_NODATA, NULL, 0, NULL);
    spin_unlock_irqrestore(&drm_lock, __irq);
    return ret;
}

static int cmd_execbuffer(unsigned long arg)
{
    struct virtgpu_execbuffer_u eb;

    struct vsubmit3d sub;

    if (copy_from_user(&eb, (const void *)(uintptr_t)arg, sizeof(eb)) != 0)
        return -EFAULT;
    if (!eb.command || !eb.size || (eb.size & 3u))
        return -EINVAL;
    if (eb.flags & (0x1u | 0x2u | 0x4u))
        return -ENOTSUP;
    memset(&sub, 0, sizeof(sub));
    sub.h.type = VGPU_CMD_SUBMIT_3D;
    sub.h.ctx_id = VGPU_CTX_ID;
    sub.size = eb.size;
    {
        u32 handles[256];
        u32 nh = 0, seq = 0;
        int ret;

        if (eb.bo_handles && eb.num_bo_handles) {
            nh = eb.num_bo_handles;
            if (nh > 256)
                nh = 256;
            if (copy_from_user(handles, (const void *)(uintptr_t)eb.bo_handles,
                               nh * sizeof(u32)) != 0)
                return -EFAULT;
        }
        ret = vgpu3d_submit_async_user(&sub, sizeof(sub),
                                       (const void *)(uintptr_t)eb.command,
                                       eb.size, VGPU_RESP_OK_NODATA, &seq);
        if (ret == -ENODEV || ret == -E2BIG)
            ret = vgpu3d_submit_user_nofence(&sub, sizeof(sub),
                                             (const void *)(uintptr_t)eb.command,
                                             eb.size, VGPU_RESP_OK_NODATA);
        else if (ret == 0 && nh) {
            u64 __irq = spin_lock_irqsave(&drm_lock);

            for (u32 i = 0; i < nh; i++) {
                struct vgpu_res *r = res_lookup(handles[i]);

                if (r && r->used && seq > r->pending_seq)
                    r->pending_seq = seq;
            }
            spin_unlock_irqrestore(&drm_lock, __irq);
        }
        return ret;
    }
}

static int cmd_wait(unsigned long arg)
{
    struct virtgpu_wait_u w;


    if (copy_from_user(&w, (const void *)(uintptr_t)arg, sizeof(w)) != 0)
        return -EFAULT;
    u32 seq = 0;
    u64 __irq = spin_lock_irqsave(&drm_lock);
    struct vgpu_res *r = res_lookup(w.handle);

    if (r)
        seq = r->pending_seq;
    spin_unlock_irqrestore(&drm_lock, __irq);
    if (seq && vgpu3d_wait_seq(seq, 15000) != 0)
        pr_info("[vgpu] wait ioctl timeout seq=%u\n", seq);
    return 0;
}

static int cmd_get_caps(unsigned long arg)
{
    struct virtgpu_get_caps_u caps;
    struct vget_capset req;
    u32 resp_len = 0;
    u8 *resp;
    int ret;

    if (copy_from_user(&caps, (const void *)(uintptr_t)arg, sizeof(caps)) != 0)
        return -EFAULT;
    if (!caps.addr || !caps.size)
        return -EINVAL;
    if (caps.capset_id != 1 && caps.capset_id != 2)
        return -EINVAL;
    u64 __irq = spin_lock_irqsave(&drm_lock);
    if (!capset_cache_valid || capset_cache_id != caps.capset_id ||
        capset_cache_ver != caps.capset_ver) {
        resp = vmalloc(VGPU_CAPSET_BUF);
        if (!resp) {
            spin_unlock_irqrestore(&drm_lock, __irq);
            return -ENOMEM;
        }
        memset(&req, 0, sizeof(req));
        req.h.type = VGPU_CMD_GET_CAPSET;
        req.capset_id = caps.capset_id;
        req.capset_version = caps.capset_ver;
        ret = vgpu3d_submit(&req, sizeof(req), VGPU_RESP_OK_CAPSET,
                            resp, VGPU_CAPSET_BUF, &resp_len);
        if (ret == 0) {
            if (resp_len <= 24 || resp_len > VGPU_CAPSET_BUF) {
                ret = -EIO;
            } else {
                capset_cache_len = resp_len - 24;
                memcpy(capset_cache, resp + 24, capset_cache_len);
                capset_cache_id = caps.capset_id;
                capset_cache_ver = caps.capset_ver;
                capset_cache_valid = true;
            }
        }
        vfree(resp);
        if (ret != 0) {
            spin_unlock_irqrestore(&drm_lock, __irq);
            return ret;
        }
    }
    {
        u32 n = caps.size < capset_cache_len ? caps.size : capset_cache_len;

        spin_unlock_irqrestore(&drm_lock, __irq);
        if (copy_to_user((void *)(uintptr_t)caps.addr, capset_cache, n) != 0)
            return -EFAULT;
        (void)n;
    }
    return 0;
}

static int cmd_gem_close(unsigned long arg)
{
    struct drm_gem_close_u gc;

    struct vgpu_res *r;

    if (copy_from_user(&gc, (const void *)(uintptr_t)arg, sizeof(gc)) != 0)
        return -EFAULT;
    u64 __irq = spin_lock_irqsave(&drm_lock);
    r = res_lookup(gc.handle);
    if (r)
        res_pool_add(r);
    spin_unlock_irqrestore(&drm_lock, __irq);
    return 0;
}

long vgpu_drm_ioctl(int fd, unsigned long cmd, unsigned long arg)
{
    (void)fd;
    if (((cmd >> 8) & 0xffu) != (u32)DRM_IOCTL_TYPE_CHAR)
        return -ENOTTY;
    switch (DRM_IOCTL_NR(cmd)) {
    case DRM_NR_VERSION:
        return cmd_version(arg);
    case DRM_NR_GEM_CLOSE:
        return cmd_gem_close(arg);
    case DRM_NR_GET_CAP:
        return cmd_get_cap(arg);
    case DRM_NR_SET_CLIENT_CAP:
        return cmd_set_client_cap(arg);
    case DRM_NR_PRIME_HANDLE:
    case DRM_NR_PRIME_FD:
        return -ENOTSUP;
    case VIRTGPU_NR_MAP:
        return cmd_map(arg);
    case VIRTGPU_NR_EXECBUFFER:
        return cmd_execbuffer(arg);
    case VIRTGPU_NR_GETPARAM:
        return cmd_getparam(arg);
    case VIRTGPU_NR_RES_CREATE:
        return cmd_res_create(arg);
    case VIRTGPU_NR_RES_INFO:
        return cmd_res_info(arg);
    case VIRTGPU_NR_TRANS_FROM:
        return cmd_transfer(arg, false);
    case VIRTGPU_NR_TRANS_TO:
        return cmd_transfer(arg, true);
    case VIRTGPU_NR_WAIT:
        return cmd_wait(arg);
    case VIRTGPU_NR_GET_CAPS:
        return cmd_get_caps(arg);
    case VIRTGPU_NR_RES_BLOB:
        return -ENOTSUP;
    case VIRTGPU_NR_CTX_INIT:
        return cmd_ctx_init(arg);
    default:
        pr_info("[vgpu] unknown ioctl cmd=%lx nr=%lx\n", cmd,
                cmd & 0xffu);
        return -ENOTTY;
    }
}

long vgpu_drm_mmap(u64 hint, u64 offset, u64 len, u64 prot, u64 flags)
{
    struct task *t = sched_current();
    struct vgpu_res *r;
    char path[64];
    void *inode = NULL;
    u64 at;

    if (!t || !t->mm)
        return -EINVAL;
    if (offset & 0xfffu)
        return -EINVAL;
    u64 __irq = spin_lock_irqsave(&drm_lock);
    r = res_lookup((u32)(offset >> PAGE_SHIFT));
    if (!r || len > r->size) {
        spin_unlock_irqrestore(&drm_lock, __irq);
        return -EINVAL;
    }
    strlcpy(path, r->path, sizeof(path));
    inode = r->inode;
    spin_unlock_irqrestore(&drm_lock, __irq);
    at = (flags & FREAX_MAP_FIXED) ? hint : 0;
    return (long)mm_mmap_file_at(t->mm, at, path, 0, len, (u32)prot, flags,
                                 inode);
}
