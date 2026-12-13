    .section .text
    .globl _start
_start:
    lis 13, _SDA_BASE_@ha
    la 13, _SDA_BASE_@l(13)
    lis 2, _SDA2_BASE_@ha
    la 2, _SDA2_BASE_@l(2)
    lwz 3, 0(1)
    addi 4, 1, 4
    clrrwi 1, 1, 4
    stwu 1, -16(1)
    li 0, 0
    stw 0, 0(1)
    bl ppc_main

    .globl sys
sys:
    mr 0, 3
    mr 3, 4
    mr 4, 5
    mr 5, 6
    mr 6, 7
    mr 7, 8
    mr 8, 9
    sc
    bnslr
    neg 3, 3
    blr
