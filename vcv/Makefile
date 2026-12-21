RACK_DIR ?= ../../deps-win/rack-sdk/Rack-SDK

# the DAW plugin's side of the bridge, shared as it is
FLAGS += -I../macos/auv3 -I../windows/vst3 -Istub -I../matron/src/platform/macos -DNOMINMAX -D_WIN32_WINNT=0x0A00
LDFLAGS += -lws2_32 -lwinmm -lshell32 -ladvapi32

SOURCES += src/SoftNorns.cpp src/link.cpp src/view.cpp
DISTRIBUTABLES += res

include $(RACK_DIR)/plugin.mk
