SECTIONS {
    .text 0 : { *(.init) *(.text .text.* .gnu.linkonce.t.*) *(.gcc.*) }
    .rodata 0 : { *(.rodata .rodata.* .gnu.linkonce.r.*) *(.sdata2 .sdata2.* .sbss2 .sbss2.*) }
    .data 0 : { *(.data .data.* .gnu.linkonce.d.*) *(.sdata .sdata.*) }
    .bss 0 : { *(.sbss .sbss.*) *(.bss .bss.*) *(COMMON) }
    /DISCARD/ : { *(.eh_frame .eh_frame_hdr) *(.comment) *(.note.*) *(.gnu.attributes) }
}
