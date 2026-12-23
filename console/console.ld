/* A console in C, executed in place : BASE is the entry of its NOR chip ($80000040 or $80080040), given to the linker.  Its data
   are in the internal RAM, the stack below $FFFCF000. */
ENTRY(_start)

SECTIONS
{
    . = BASE;
    .text : { *(.start) *(.text .text.*) *(.rodata .rodata.*) }
    __data_load = .;

    .data 0xFFFC0000 : AT(__data_load) { __data_start = .; *(.data .data.*) __data_end = .; }
    __data_length = __data_end - __data_start;
    .bss : { __bss_start = .; *(.bss .bss.* COMMON) __bss_end = .; }

    ASSERT(__data_load + __data_length - BASE <= 0x80000 - 64, "console too big for a NOR chip")
    ASSERT(. <= 0xFFFCE000, "data of the console too big for the internal RAM")
}
