# EarCam firmware: our application, included by extern/OpenTXW81X/project/Makefile (include $(EARCAM_APP_MK)).
# Build with tools/fw; it sets EARCAM_APP_MK to this file, EARCAM_GEN to the folder of the generated
# page_html.h (build/firmware/gen) and APP_VERSION.
EARCAM_FW  := $(abspath $(dir $(EARCAM_APP_MK)))
EARCAM_SRC := $(wildcard $(EARCAM_FW)/main/*.c)

CFLAGS   += -DEARCAM_FW
INCLUDES += -I$(EARCAM_FW)/main -I$(EARCAM_GEN)
SRC_C    += $(EARCAM_SRC)

# only our own files: version string and all warnings (the SDK would drown in them)
$(EARCAM_SRC:.c=.o): CFLAGS += -DEARCAM_FW_VERSION=\"$(APP_VERSION)\" -Wall -Wno-unused-variable
