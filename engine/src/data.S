/* Binary blobs linked into the ELF. Include paths come from the Makefile (-Wa,-I). */
    .section .rodata
    .balign 128
    .global level_bin
level_bin:
    .incbin "level.bin"

    .balign 16
    .global sio2man_irx
sio2man_irx:
    .incbin "sio2man.irx"
    .global sio2man_irx_end
sio2man_irx_end:

    .balign 16
    .global padman_irx
padman_irx:
    .incbin "padman.irx"
    .global padman_irx_end
padman_irx_end:
