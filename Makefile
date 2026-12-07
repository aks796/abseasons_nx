#---------------------------------------------------------------------------------
# Angry Birds Seasons -- Nintendo Switch wrapper (32-bit / AArch32)
#
# Ships NO game code and NO game assets: the game's own APK (the player's
# copy, any name) is read at run time; its library is unpacked from it on the
# first launch; its assets are read from the APK itself.
#
# The build is the android32 runtime's (runtime/runtime.mk: devkitARM +
# libnx32 + mesa32 from portlibs32/); ./build.sh runs it in the toolchain
# container. Output: abseasons_nx.nsp, which the launcher NRO carries
# (launcher/).
#---------------------------------------------------------------------------------
TARGET               := abseasons_nx
PORT_NPDM_PROGRAM_ID := 0x0100000000001017
include runtime/runtime.mk

# The controller script and the hand cursor's pictures, assembled in with
# .incbin (not seen by -MMD).
$(BUILD)/abse_res.o: $(SOURCES)/abse_ctl.lua $(wildcard $(SOURCES)/cursor/*.png)
