GDK ?= C:/sgdk
# The online mode reads 16-bit values a byte at a time out of packets at odd addresses: tell GCC the 68000 can't
# read a word from an odd address, or it may join two byte reads into one (an ADDRESS ERROR on the console).
EXTRA_FLAGS += -mstrict-align
include $(GDK)/makefile.gen
