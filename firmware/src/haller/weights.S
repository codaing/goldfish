/* The Haller weights, kept in flash and read in place (16-byte aligned, as the engine needs): the engine's blob
   (HALLER_MODEL_FILE, haller-2.bin of the haller-2 release) and its 8-bit networks for this build (HW8_WEIGHTS_FILE),
   both made and checked by haller/weights.py at build time (haller/pio_weights.py). */
#ifdef __EMSCRIPTEN__
    .section .rodata.haller_weights,"",@
#else
    .section .rodata.haller_weights,"a",%progbits
#endif
    .balign 16
    .global haller_model_blob, haller_model_blob_end, haller_int8_blob, haller_int8_blob_end
    .global hw8_weights, hw8_weights_end
haller_model_blob:
    .incbin HALLER_MODEL_FILE
haller_model_blob_end:
    .balign 16
haller_int8_blob:
hw8_weights:
    .incbin HW8_WEIGHTS_FILE
haller_int8_blob_end:
hw8_weights_end:
    .size haller_model_blob, haller_model_blob_end - haller_model_blob
    .size haller_int8_blob, haller_int8_blob_end - haller_int8_blob
    .size hw8_weights, hw8_weights_end - hw8_weights
    .size haller_model_blob_end, 0
    .size haller_int8_blob_end, 0
    .size hw8_weights_end, 0
