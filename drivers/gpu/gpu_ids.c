/* SPDX-License-Identifier: Apache-2.0 */
/*
 * FREAX GPU display-device family identification.
 *
 * PCI vendor/device tables for Intel, AMD, NVIDIA, VMware SVGA, VirtIO GPU
 * and Bochs VGA (full backend sources in drivers/gpu/freax-gpu/).
 */
#include "gpu_internal.h"

#define GPU_VENDOR_VIRTIO   0x1af4
#define GPU_VENDOR_VMWARE   0x15ad
#define GPU_VENDOR_INTEL    0x8086
#define GPU_VENDOR_AMD      0x1002
#define GPU_VENDOR_NVIDIA   0x10de
#define GPU_VENDOR_QEMU     0x1234

static bool gpu_id_in_list(const u16 *ids, usize count, u16 id)
{
    for (usize i = 0; i < count; i++) {
        if (ids[i] == id)
            return true;
    }
    return false;
}

/* FREAX GPU intel/intel_device.cpp Haswell GT1/GT2/GT3 and
 * intel/intel_skylake_device.cpp Skylake IDs. */
static const u16 gpu_intel_ids[] = {
    0x0402, 0x0406, 0x0a02, 0x0a06, 0x0a0e, 0x0d02, 0x0d06,
    0x0412, 0x0416, 0x0a12, 0x0a16, 0x0a1e, 0x0d12, 0x0d16,
    0x0422, 0x0426, 0x0a22, 0x0a26, 0x0a2e, 0x0d22, 0x0d26,
    0x1916,
};

/* FREAX GPU amd/probe.cpp: RX Vega 0x687f plus Vega10 workstation boards. */
static const u16 gpu_amd_ids[] = {
    0x687f, 0x6861, 0x6863, 0x6868,
};

/* FREAX GPU nvidia/boot.cpp supported PCI tables (R570.190). */
static const u16 gpu_nvidia_ids[] = {
    /* Turing TU10x/TU11x */
    0x1e02, 0x1e04, 0x1e07, 0x1e81, 0x1e82, 0x1e84, 0x1e87,
    0x1e89, 0x1e90, 0x1e91, 0x1e93, 0x1ec2, 0x1ec7, 0x1ed0,
    0x1ed1, 0x1ed3, 0x1f02, 0x1f03, 0x1f06, 0x1f07, 0x1f08,
    0x1f0a, 0x1f10, 0x1f11, 0x1f12, 0x1f14, 0x1f15, 0x1f42,
    0x1f47, 0x1f50, 0x1f51, 0x1f54, 0x1f55, 0x1f82, 0x1f83,
    0x1f91, 0x1f95, 0x1f96, 0x1f99, 0x1f9d, 0x1fdd, 0x2182,
    0x2184, 0x2187, 0x2188, 0x2191, 0x2192, 0x21c4, 0x21d1,
    /* Ampere GA10x */
    0x2203, 0x2204, 0x2206, 0x2207, 0x2208, 0x220a, 0x2216,
    0x2414, 0x2420, 0x2460, 0x2482, 0x2484, 0x2486, 0x2487,
    0x2488, 0x2489, 0x249c, 0x249d, 0x24a0, 0x24c7, 0x24c9,
    0x24dc, 0x24dd, 0x24e0, 0x2503, 0x2504, 0x2507, 0x2508,
    0x2520, 0x2521, 0x2523, 0x2544, 0x2560, 0x2563, 0x2582,
    0x2584, 0x25a0, 0x25a2, 0x25a5, 0x25ab, 0x25ac, 0x25e0,
    0x25e2, 0x25e5, 0x25ec,
    /* Ada */
    0x2684, 0x2685, 0x2689, 0x2702, 0x2704, 0x2705, 0x2709,
    0x2717, 0x2757, 0x2782, 0x2783, 0x2786, 0x2788, 0x27a0,
    0x27e0, 0x2803, 0x2805, 0x2808, 0x2820, 0x2860, 0x2882,
    0x28a0, 0x28a1, 0x28e0, 0x28e1,
    /* Blackwell */
    0x2b85, 0x2b87, 0x2c02, 0x2c05, 0x2c18, 0x2c58, 0x2c19,
    0x2c59, 0x2d04, 0x2d05, 0x2d18, 0x2d58, 0x2d19, 0x2d59,
    0x2d98, 0x2dd8, 0x2f04, 0x2f18, 0x2f58,
};

/* FREAX GPU svga/vmware_svga.cpp primary ID, plus common SVGA II/3 IDs. */
static const u16 gpu_svga_ids[] = {
    0x0405, 0x0406, 0x0710,
};

/* VirtIO GPU modern (0x1050) and transitional (0x1010) PCI IDs. */
static const u16 gpu_virtio_ids[] = {
    0x1050, 0x1010,
};

const char *gpu_driver_family(const struct pci_dev *pci, bool *known_id)
{
    bool display = pci->class_code == 0x03;
    u16 vendor = pci->vendor;
    u16 device = pci->device;

    if (known_id)
        *known_id = false;
    if (vendor == GPU_VENDOR_VIRTIO &&
        gpu_id_in_list(gpu_virtio_ids, ARRAY_SIZE(gpu_virtio_ids), device)) {
        if (known_id)
            *known_id = true;
        return "virtio-gpu";
    }
    if (vendor == GPU_VENDOR_VMWARE && display) {
        if (known_id)
            *known_id = gpu_id_in_list(gpu_svga_ids, ARRAY_SIZE(gpu_svga_ids),
                                       device);
        return "vmware-svga";
    }
    if (vendor == GPU_VENDOR_INTEL && display) {
        if (known_id)
            *known_id = gpu_id_in_list(gpu_intel_ids,
                                       ARRAY_SIZE(gpu_intel_ids), device);
        return "intel";
    }
    if (vendor == GPU_VENDOR_AMD && display) {
        if (known_id)
            *known_id = gpu_id_in_list(gpu_amd_ids,
                                       ARRAY_SIZE(gpu_amd_ids), device);
        return "amd";
    }
    if (vendor == GPU_VENDOR_NVIDIA && display) {
        if (known_id)
            *known_id = gpu_id_in_list(gpu_nvidia_ids,
                                       ARRAY_SIZE(gpu_nvidia_ids), device);
        return "nvidia";
    }
    if (vendor == GPU_VENDOR_QEMU && device == 0x1111) {
        if (known_id)
            *known_id = true;
        return "bochs-vga";
    }
    if (!display)
        return NULL;
    if (pci->subclass == 0x00)
        return "vga";
    return "display";
}
