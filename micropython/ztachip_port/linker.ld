/*
This is free and unencumbered software released into the public domain.

Anyone is free to copy, modify, publish, use, compile, sell, or
distribute this software, either in source code form or as a compiled
binary, for any purpose, commercial or non-commercial, and by any
means.
*/
OUTPUT_FORMAT("elf32-littleriscv", "elf32-littleriscv", "elf32-littleriscv")
OUTPUT_ARCH(riscv)
ENTRY(crtStart)

MEMORY {
  RAM      (rwx): ORIGIN = 0x00010000, LENGTH = 255m
  TCM      (rwx): ORIGIN = 0x00000000, LENGTH = 16k
}

_stack_size = 12000;

SECTIONS {

  ._vector ORIGIN(TCM): {
    *crt.o(.start_jump);
    */base/task.o(.text);
  } > TCM 

  dtcm :
  { 
    . = ALIGN(4);
    _sdtcm = .;   /* create a global symbol at dtcm start */
    *(.dtcm)
    *(.dtcm*)
    . = ALIGN(4);
    _edtcm = .;   /* create a global symbol at dtcm end */
  } >TCM

  ._stack (NOLOAD):
  {
    . = ALIGN(16);
    PROVIDE (_stack_end = .);
    . = . + _stack_size;
    . = ALIGN(16);
    PROVIDE (_stack_start = .);
  } > TCM 

  .bss (NOLOAD) : {
    . = ALIGN(4);
    /* This is used by the startup in order to initialize the .bss secion */
    _bss_start = .;
    *(.sbss*)
    *(.gnu.linkonce.sb.*)
    *(.bss .bss.*)
    *(.gnu.linkonce.b.*)
    *(COMMON)
    . = ALIGN(4);
    _bss_end = .;
  } > RAM 

  /* Match SW/linker.ld. The SDK compiles .m files with -fdata-sections
     even when it is linked as libzta.a. Collect their program images
     before the general .data wildcard. Otherwise the order of archive
     members determines whether an instruction fetch crosses an AXI page. */
  /* The two-byte length at offset 14 puts the first instruction on a
     16-byte beat. Multi-page CNN programs then split at page boundaries. */
  .cnn_code (ALIGN(4096) + 14) : SUBALIGN(2) {
    *cnn.m.o(.data.zta_pcore_img)
  } > RAM

  /* Align the pointwise payload after its two-byte length header as well. */
  .point_code (ALIGN(4096) + 14) : SUBALIGN(2) {
    *point.m.o(.data.zta_pcore_img)
  } > RAM

  .channel_code (ALIGN(4096) + 14) : SUBALIGN(2) {
    *channel.m.o(.data.zta_pcore_img)
  } > RAM

  .depth_pair_code (ALIGN(4096) + 14) : SUBALIGN(2) {
    *cnn_dwp.m.o(.data.zta_pcore_img)
  } > RAM

  .depth_code (ALIGN(4096) + 14) : SUBALIGN(2) {
    *cnn_dw.m.o(.data.zta_pcore_img)
  } > RAM

  /* Give each remaining program a separate 4 KiB-aligned start. */
  .pcore_images : ALIGN(4096) SUBALIGN(4096) {
    *(.data.zta_pcore_img)
  } > RAM

  .data :
  {
    *(.rdata)
    *(.rodata .rodata.*)
    *(.gnu.linkonce.r.*)
    *(.data .data.*)
    *(.gnu.linkonce.d.*)
    . = ALIGN(8);
    PROVIDE( __global_pointer$ = . + 0x800 );
    *(.sdata .sdata.*)
    *(.gnu.linkonce.s.*)
    . = ALIGN(8);
    *(.srodata.cst16)
    *(.srodata.cst8)
    *(.srodata.cst4)
    *(.srodata.cst2)
    *(.srodata .srodata.*)
  } > RAM

  .rodata         :
  {
    *(.rdata)
    *(.rodata .rodata.*)
    *(.gnu.linkonce.r.*)
  } > RAM

  .noinit (NOLOAD) : {
    . = ALIGN(4);
    *(.noinit .noinit.*)
    . = ALIGN(4);
  } > RAM

  .memory : {
    *(.text .text.*);
  } > RAM

  .ctors          :
  {
    . = ALIGN(4);
    _ctors_start = .;
    KEEP(*(.init_array*))
    KEEP (*(SORT(.ctors.*)))
    KEEP (*(.ctors))
    . = ALIGN(4);
    _ctors_end = .;
    PROVIDE ( END_OF_SW_IMAGE = . );
  } > RAM

  /* Keep the heap last, after all program/static-data sections in RAM.
     The stack and dtcm section are in TCM and do not consume this RAM. */
  ._user_heap (NOLOAD) :
  {
    . = ALIGN(16);
    _heap_start = .;
    end = .;
    _end = .;

    /* Fill the remaining configured RAM without adding file contents. */
    . = ABSOLUTE(ORIGIN(RAM) + LENGTH(RAM));
    _heap_end = .;
  } > RAM

  /* Absolute linker symbol: heap capacity in bytes for this build. */
  _heap_size = _heap_end - _heap_start;
}
