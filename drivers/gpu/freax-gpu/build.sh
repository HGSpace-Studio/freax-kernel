#!/bin/sh
# FREAX GPU source tree entry point.
# The active Freax kernel build compiles drivers/gpu/vmware_svga.c and
# drivers/gpu/virtio_gpu.c through the main Freax Makefile.
set -eu
printf '%s\n' 'FREAX GPU: build through the Freax root Makefile; full backend sources live in drivers/gpu/freax-gpu.'
