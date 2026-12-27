/* Binary blobs linked into the ELF. Include paths are passed with -Wa,-I */
    .section .rodata
    .balign 128
    .global world_bin
world_bin:
    .incbin "room.bin"
    .global world_bin_end
world_bin_end:

    .balign 16
    .global fx_bin
fx_bin:
    .incbin "fx.bin"
    .global fx_bin_end
fx_bin_end:

    .balign 128
    .global tex_bin
tex_bin:
    .incbin "tex.bin"
    .global tex_bin_end
tex_bin_end:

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
