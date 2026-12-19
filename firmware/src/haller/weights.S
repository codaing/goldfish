/* Shared Haller-2 Lite weights, stored in flash and opened in place. */
#if defined(__EMSCRIPTEN__)
.section .rodata.hw8_weights,"",@progbits
#else
.section .rodata.hw8_weights,"a",%progbits
#endif
    .balign 16
    .global hw8_weights, hw8_weights_end
hw8_weights:
    .incbin HW8_WEIGHTS_FILE
hw8_weights_end:
