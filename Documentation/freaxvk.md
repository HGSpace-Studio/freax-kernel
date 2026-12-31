# FreaxVK software renderer

`usr/lib/vk_soft.c/.h` is a small Vulkan-style software rendering pipeline
subset for Freax (device target, pipeline state, 4x4 matrices, vertex
buffers, indexed draw, z-buffer and alpha blending).  The FXUI demo
`usr/fxvk.c` (`/bin/fxvk`, Start > All apps > Accessories) rotates a depth
tested cube.

It is intentionally labelled a subset: it is not a conformant Vulkan 1.3
ICD and does not implement SPIR-V, descriptors, queues or swapchains.
A full Vulkan/OpenGL 4.4 port (for example Mesa lavapipe/llvmpipe) remains a
separate large porting project.
