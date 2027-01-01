/* SPDX-License-Identifier: GPL-2.0-only */
	.section .rodata
	.macro file name, path
	.global d_\name
	.global d_\name\()_end
	.balign 8
d_\name:	.incbin "\path"
d_\name\()_end:
	.byte 0
	.endm
	file regular, "NotoSans-Regular.ttf"
	file bold, "NotoSans-SemiBold.ttf"
	file mono, "NotoSansMono-Regular.ttf"
	file roots, "tv-roots.pem"
	file messages, "Messages"
	file default_css, "default.css"
	file internal_css, "internal.css"
	file quirks_css, "quirks.css"
	.section .note.GNU-stack,"",%progbits
