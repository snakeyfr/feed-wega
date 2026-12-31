	.section .rodata, "a", %progbits
	.balign 4
	.global font_bits
font_bits:
	.incbin "font_bits.bin"
	.balign 4
	.global ui_pal
ui_pal:
	.incbin "ui_pal.bin"
