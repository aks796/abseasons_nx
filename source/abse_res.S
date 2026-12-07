/* abse_res.S -- files built into the program: the controller script that
 * runs inside the game's Lua (abse_lua.c) and the hand cursor's pictures
 * (abse_cursor.c). Paths are relative to the project root, where make runs.
 * MIT. */
	.section .rodata.abse_res, "a"
	.balign 4
	.global abse_ctl_lua
abse_ctl_lua:
	.incbin "source/abse_ctl.lua"
abse_ctl_lua_end:
	.byte 0
	.balign 4
	.global abse_ctl_lua_size
abse_ctl_lua_size:
	.word abse_ctl_lua_end - abse_ctl_lua

	.macro abse_file name, path
	.balign 4
	.global \name
\name:
	.incbin "\path"
\name\()_end:
	.balign 4
	.global \name\()_size
\name\()_size:
	.word \name\()_end - \name
	.endm

	abse_file abse_hand_point_png, source/cursor/hand_point.png
	abse_file abse_hand_click_png, source/cursor/hand_click.png
	abse_file abse_hand_hover_png, source/cursor/hand_hover.png
	abse_file abse_hand_grab_png, source/cursor/hand_grab.png
