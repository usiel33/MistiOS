/* MistiOS - script del enlazador: el kernel se carga y ejecuta en 1 MB */
ENTRY(_start)

SECTIONS
{
    . = 0x100000;

    __kernel_start = .;

    .text : {
        *(.text.entry)
        *(.text*)
    }

    .rodata : { *(.rodata*) }

    .data : { *(.data*) }

    .bss : {
        __bss_start = .;
        *(COMMON)
        *(.bss*)
        __bss_end = .;
    }

    __kernel_end = .;

    /DISCARD/ : {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
    }
}
