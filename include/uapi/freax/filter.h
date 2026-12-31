#ifndef FREAX_UAPI_FILTER_H
#define FREAX_UAPI_FILTER_H

typedef __UINT32_TYPE__  freax_u32;
typedef __UINT16_TYPE__  freax_u16;
typedef __UINT8_TYPE__   freax_u8;

#define FX_FILTER_MAX_INSNS 64

#define FX_BPF_LD   0x00
#define FX_BPF_LDX  0x01
#define FX_BPF_ALU  0x04
#define FX_BPF_JMP  0x05
#define FX_BPF_RET  0x06
#define FX_BPF_MISC 0x07

#define FX_BPF_W    0x00
#define FX_BPF_H    0x08
#define FX_BPF_B    0x10
#define FX_BPF_IMM  0x00
#define FX_BPF_ABS  0x20

#define FX_BPF_ADD  0x00
#define FX_BPF_SUB  0x10
#define FX_BPF_AND  0x50
#define FX_BPF_OR   0x40
#define FX_BPF_K    0x00
#define FX_BPF_X    0x08

#define FX_BPF_JA   0x00
#define FX_BPF_JEQ  0x10
#define FX_BPF_JGT  0x20
#define FX_BPF_JGE  0x30

struct fx_filter_insn {
    freax_u16 code;
    freax_u8 jt;
    freax_u8 jf;
    freax_u32 k;
} __attribute__((packed));

#endif
