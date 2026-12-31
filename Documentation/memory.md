# 内存管理

## 数据流

```
freax_boot_info.memory_map (tag 3)
   -> mm_memblock_build()          mm/memblock.c 的静态区域表（最多 128 项）
   -> mm_boot_memory_limit()       可用区最高物理地址 -> max_pfn
   -> page_array_reserve()         为 struct page 数组预留物理区间
   -> page_allocator_reserve_boot() 标记内核镜像所在页
   -> reserve_bootloader_ranges()  标记 bootloader 声明的区间
   -> buddy_build()                可用区按 2^order 归还到 zone 空闲链表
```

## memblock

- 只保存引导器给出的区间及其类型（available / reserved / ACPI / bootloader / bad）。
- 类型 6（bootloader）不会被 buddy 回收，内核初始化后可选择性释放。
- 所有区间在使用前做 `base + size < base` 的溢出检查。
- `mm_range_reserved()` 用于"这块物理区间是否可以安全占用"的判定，页表、页数组都依赖它。

## buddy

- zone 划分：DMA（<16 MiB）、DMA32（<4 GiB）、Normal。
- order 0..10，每个 order 三条迁移类型链表（Unmovable/Reclaimable/Movable）。
- 分配：从请求 order 向上找第一个非空链表，分裂时把后半块放回低 order 链表。
- 释放：与 buddy（`pfn ^ (1 << order)`）合并，要求同 order、同迁移类型、同 zone。
- 空闲页统计同时维护 `zone.free_pages` 与全局 `free_bytes`。

## slab

- 12 个尺寸等级：16/32/48/64/96/128/192/256/512/1024/2048/4096。
- 每个 slab 头部 128 字节，对象区从 +128 开始，`obj_size` 按 16 字节对齐。
- 空闲对象用对象本身前 4 字节做链表，`free_head` 为 0xFFFFFFFF 表示空。
- 对象分配位图在释放前检测双重释放；多页 slab 中每页记录所属 slab 头。
- 每个缓存维护 partial/full 两条链表；分配优先取 partial，满则迁移到 full。
- 大于 4096 字节的分配走 `large_alloc`：按 order 申请整页，页首记录 magic 与 order，
  各页回指头页，`kfree` 依 `PAGE_FLAG_LARGE` 判定并整块归还。
- large 块只接受 payload 起始地址释放；`ksize` 返回扣除页首元数据后的可写容量。
- `kmalloc_aligned` 保存对齐头与原始指针，`kfree` 可归还页边界上的对齐分配。
- 普通对象的原生起始地址优先走直接释放，避免对象内容误判为对齐分配头。
- `kfree` 校验指针按对象步长对齐且索引在 `total` 内，防止野指针破坏链表。

## 页表重建（arch/x86_64/mm/paging.c）

引导器页表只作为起点，内核重新构建：

| 区域 | 内容 | 标志 |
|------|------|------|
| `0xFFFF8000_00000000 + phys` | RAM 与低 4 GiB（覆盖 MMIO/帧缓冲） | 普通 RAM 为 RW、GLOBAL；内核 text/rodata 与模块页另行逐页收紧 |
| `0xFFFFFFFF_80000000 + phys` | 内核镜像 | text RX、只读段 R/NX、data/bss RW/NX |
| 模块专用高半区 VA | 已签名模块的分节映射 | 重定位时 RW/NX；入口前 text RX、rodata R/NX、data RW/NX |

- 页表内存来自 `.bss` 中的 `early_pool`（512 页），`alloc_table()` 每次清零。
- 注意 `early_pool` 位于内核镜像内，物理地址必须用 `__pa_kernel()`（减去内核基址），
  不能用直接映射的 `__pa()`。
- 恒等映射在内核接管后拆除；若需要 AP trampoline，再临时建立。
- 内核镜像按 4 KiB 分页，text 与只读段的物理页在直接映射中同样只读。
  模块页的直映别名为 NX，text/rodata 别名另为只读；模块权限切换和卸载前
  等待在线 CPU 的 TLB 确认。普通 RAM 的直映仍可执行，不能宣称全局 W^X。
  模块卸载只对摘要绑定、已审查的演示载荷开放；未审查模块保留并拒绝卸载。

## 不变量

1. `page_array` 覆盖 `[0, max_pfn)`，越界访问返回 NULL。
2. 任何标记为 `PAGE_FLAG_RESERVED` 的页不得进入 buddy。
3. `mm_lock` 保护 buddy 的空闲链表与计数；`slab_cache.lock` 保护各自的对象链表。
4. 内核镜像物理区间同时被页数组预留与 memblock 标记保护，二者必须一致。
