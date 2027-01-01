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
  RAM      (rwx): ORIGIN = 0x00004000, LENGTH = 255m
  TCM      (rwx): ORIGIN = 0x00000000, LENGTH = 16k
}

_stack_size = 8000;

SECTIONS {

  ._vector ORIGIN(TCM): {
    *crt.o(.start_jump);
    */base/task.o(.text);
    /* Keep short accelerator command loops out of the DDR instruction cache. */
    *(.tcm_text .tcm_text.*)
  } > TCM 

  ._stack (NOLOAD):
  {
    . = ALIGN(16);
    PROVIDE (_stack_end = .);
    . = . + _stack_size;
    . = ALIGN(16);
    PROVIDE (_stack_start = .);
  } > TCM 

  /* A JTAG restart can leave TCM intact while a different program is
     resident in the PCOREs. Load the initializer for last_image with
     each ELF so the first kernel always uploads its program. */
  .TCM_DATA :
  {
    . = ALIGN(4);
    *(.tcm_data)
    *(.tcm_data.*)
    . = ALIGN(4);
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

  /* The YOLO convolution program spans a page. Offset its two-byte
     length so every program fetch starts on a 16-byte AXI beat. */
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

  /* Standalone builds use -fdata-sections. Keep each PCORE image on its
     own page so reference library data cannot shift the program transfer
     across a 4 KiB AXI boundary. Empty sections allocate no space. */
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

  /* Keep the heap after all program/static-data sections in RAM.
     The stack is in TCM, so no stack reservation is needed here. */
  ._user_heap (NOLOAD) :
  {
    . = ALIGN(16);
    _heap_start = .;
    end = .;
    _end = .;

    /* Reserve the remaining configured RAM without adding file contents. */
    . = ABSOLUTE(ORIGIN(RAM) + LENGTH(RAM));
    _heap_end = .;
  } > RAM

  /* Absolute linker symbol: available heap bytes for this build. */
  _heap_size = _heap_end - _heap_start;
}
