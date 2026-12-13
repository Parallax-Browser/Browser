    .section .text
    .globl ppc_swap
    .type ppc_swap, @function
ppc_swap:
    mflr 0
    stw 0, 4(3)
    mfcr 0
    stw 0, 8(3)
    stw 1, 0(3)
    stw 2, 12(3)
    stw 13, 16(3)
    stmw 14, 20(3)
    stfd 14, 96(3)
    stfd 15, 104(3)
    stfd 16, 112(3)
    stfd 17, 120(3)
    stfd 18, 128(3)
    stfd 19, 136(3)
    stfd 20, 144(3)
    stfd 21, 152(3)
    stfd 22, 160(3)
    stfd 23, 168(3)
    stfd 24, 176(3)
    stfd 25, 184(3)
    stfd 26, 192(3)
    stfd 27, 200(3)
    stfd 28, 208(3)
    stfd 29, 216(3)
    stfd 30, 224(3)
    stfd 31, 232(3)
    lfd 14, 96(4)
    lfd 15, 104(4)
    lfd 16, 112(4)
    lfd 17, 120(4)
    lfd 18, 128(4)
    lfd 19, 136(4)
    lfd 20, 144(4)
    lfd 21, 152(4)
    lfd 22, 160(4)
    lfd 23, 168(4)
    lfd 24, 176(4)
    lfd 25, 184(4)
    lfd 26, 192(4)
    lfd 27, 200(4)
    lfd 28, 208(4)
    lfd 29, 216(4)
    lfd 30, 224(4)
    lfd 31, 232(4)
    lmw 14, 20(4)
    lwz 13, 16(4)
    lwz 2, 12(4)
    lwz 1, 0(4)
    lwz 0, 8(4)
    mtcr 0
    lwz 0, 4(4)
    mtlr 0
    blr
    .size ppc_swap, . - ppc_swap

    .globl ppc_start
    .type ppc_start, @function
ppc_start:
    mr 3, 15
    mr 4, 16
    mtctr 14
    bctrl
    trap
    .size ppc_start, . - ppc_start
