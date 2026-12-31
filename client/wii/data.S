	.section .rodata, "a", @progbits
	.balign 4
	.global font_bits
font_bits:
	.incbin "font_bits.bin"
	.balign 4
	.global ui_pal
ui_pal:
	.incbin "ui_pal.bin"
	.balign 32
	.global pa_clips
pa_clips:
	.incbin "pa.bin"
	.balign 32
	.global sfx_clips
sfx_clips:
	.incbin "sfx.bin"
	.global clips_end
clips_end:
	.balign 4
