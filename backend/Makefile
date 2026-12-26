# evod: the core plus one shared object per module.
#
#   make                      evod + build/modules/*.so (all modules)
#   make MODULES="dvb ca-softcam"
#   make STATIC=1             modules linked into evod (no dlopen)
#   make test                 host tests (core, module loading, SEC, FBC, EIT)
#   make install DESTDIR=...  /usr/bin/evod, /usr/lib/evo/modules/*.so
#
# Each module lives in modules/<name>/ with a module.mk that sets
#   <name>_SRCS    sources, relative to the module directory
#   <name>_SHARED  code from lib/ it links in (demux psi …), built once
#   <name>_CFLAGS  extra compiler flags (pkg-config --cflags of its libraries)
#   <name>_LIBS    libraries the module links against
# The buildsystem package (package/evo) passes the cross compiler, the
# pkg-config of its staging tree and MODULES from the menuconfig options.

CXX        ?= g++
# C sources from outside (libeplayer3 in the player module)
ifeq ($(origin CC),default)
CC         := gcc
endif
CFLAGS     ?= -O2 -g
PKG_CONFIG ?= pkg-config
CXXFLAGS   ?= -O2 -g
override CXXFLAGS += -std=c++17 -Wall -Wextra -fPIC -fvisibility=hidden -Icore -Iinclude -Ilib
LDFLAGS    ?=

JSONCPP_CFLAGS ?= $(shell $(PKG_CONFIG) --cflags jsoncpp 2>/dev/null)
JSONCPP_LIBS   ?= $(shell $(PKG_CONFIG) --libs jsoncpp 2>/dev/null || echo -ljsoncpp)
override CXXFLAGS += $(JSONCPP_CFLAGS)

PUGIXML_CFLAGS ?= $(shell $(PKG_CONFIG) --cflags pugixml 2>/dev/null)
PUGIXML_LIBS   ?= $(shell $(PKG_CONFIG) --libs pugixml 2>/dev/null || echo -lpugixml)

# libcurl: lib/fetch (iptv, weather, metadata)
CURL_CFLAGS ?= $(shell $(PKG_CONFIG) --cflags libcurl 2>/dev/null)
CURL_LIBS   ?= $(shell $(PKG_CONFIG) --libs libcurl 2>/dev/null || echo -lcurl)

MHD_CFLAGS ?= $(shell $(PKG_CONFIG) --cflags libmicrohttpd 2>/dev/null)
MHD_LIBS   ?= $(shell $(PKG_CONFIG) --libs libmicrohttpd 2>/dev/null || echo -lmicrohttpd)

B := build
ALL_MODULES := $(filter-out example,$(notdir $(wildcard modules/*)))
MODULES ?= $(ALL_MODULES)
STATIC ?= 0

# a module.mk may bring rules of its own (generated sources): not the default
.DEFAULT_GOAL := all
$(foreach m,$(MODULES) example,$(eval include modules/$(m)/module.mk))

CORE_SRCS := core/core.cpp core/http.cpp
CORE_OBJS := $(CORE_SRCS:%.cpp=$(B)/%.o)

mod_objs = $(addprefix $(B)/modules/$(1)/,$($(1)_SRCS:.cpp=.o))
shared_objs = $(addprefix $(B)/lib/,$(addsuffix .o,$($(1)_SHARED)))

ifeq ($(STATIC),1)
override CXXFLAGS += -DEVO_STATIC_MODULES
EVOD_EXTRA := $(foreach m,$(MODULES),$(call mod_objs,$(m))) $(sort $(foreach m,$(MODULES),$(call shared_objs,$(m))))
EVOD_LIBS  := $(foreach m,$(MODULES),$($(m)_LIBS))
SOS :=
else
EVOD_EXTRA :=
EVOD_LIBS  :=
SOS := $(MODULES:%=$(B)/modules/%.so)
endif

all: $(B)/evod $(SOS)

# -rdynamic: modules resolve the core's symbols (Response::json, …) from evod
$(B)/evod: $(CORE_OBJS) $(B)/core/main.o $(EVOD_EXTRA)
	$(CXX) $(LDFLAGS) -rdynamic -o $@ $^ $(EVOD_LIBS) $(JSONCPP_LIBS) $(MHD_LIBS) -ldl -lpthread

$(B)/modules/%.so:
	$(CXX) $(LDFLAGS) -shared -o $@ $(call mod_objs,$*) $(call shared_objs,$*) $($*_LIBS)

# the .so of a module depends on its objects (second expansion per module)
$(foreach m,$(MODULES) example,$(eval $(B)/modules/$(m).so: $(call mod_objs,$(m)) $(call shared_objs,$(m))))
$(foreach m,$(MODULES) example,$(eval $(call mod_objs,$(m)): override CXXFLAGS += $($(m)_CFLAGS) -Imodules/$(m)))

$(B)/core/http.o: override CXXFLAGS += $(MHD_CFLAGS)
$(B)/lib/fetch.o: override CXXFLAGS += $(CURL_CFLAGS)

$(B)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -MMD -MP -c -o $@ $<

-include $(shell find $(B) -name '*.d' 2>/dev/null)

install: all
	install -D -m 755 $(B)/evod $(DESTDIR)/usr/bin/evod
	$(foreach s,$(SOS),install -D -m 644 $(s) $(DESTDIR)/usr/lib/evo/modules/$(notdir $(s));)

# ---------------------------------------------------------------- host tests

TESTS := $(B)/test/core_test $(B)/test/sec_test $(B)/test/fbc_test $(B)/test/devices_test $(B)/test/dvb_test $(B)/test/epg_test $(B)/test/ca_test $(B)/test/iptv_test $(B)/test/waipu_test $(B)/test/lists_test $(B)/test/multiboot_test $(B)/test/frontpanel_test $(B)/test/meta_test $(B)/test/logos_test $(B)/test/ait_test $(B)/test/videomode_test $(B)/test/channels_test $(B)/test/ci_test $(B)/test/ciplus_test $(B)/test/routes_test $(B)/test/spectrum_test

$(B)/test/core_test: $(B)/test/core_test.o $(CORE_OBJS) $(B)/modules/example.so
	$(CXX) -rdynamic -o $@ $(B)/test/core_test.o $(CORE_OBJS) $(JSONCPP_LIBS) $(MHD_LIBS) -ldl -lpthread

$(B)/test/sec_test: $(B)/test/sec_test.o $(B)/modules/dvb/sec.o
	$(CXX) -o $@ $^

# neutrino's Catch test of the FBC manager (test/support/catch.hpp)
$(B)/test/fbc_test: $(B)/test/fbc_test.o $(B)/modules/dvb/fbc.o
	$(CXX) -o $@ $^

$(B)/test/devices_test: $(B)/test/devices_test.o $(B)/modules/dvb/devices.o
	$(CXX) -o $@ $^

$(B)/test/dvb_test: $(B)/test/dvb_test.o $(B)/modules/dvb/tunercfg.o $(B)/modules/dvb/sec.o $(B)/modules/dvb/scan.o $(B)/lib/psi.o $(B)/lib/eit.o $(B)/lib/sdt.o
	$(CXX) -o $@ $^ $(JSONCPP_LIBS) $(PUGIXML_LIBS)

$(B)/test/epg_test: $(B)/test/epg_test.o $(B)/lib/eit.o $(B)/modules/epg/store.o
	$(CXX) -o $@ $^ -lpthread

$(B)/test/ca_test: $(B)/test/ca_test.o $(B)/lib/capmt.o
	$(CXX) -o $@ $^

$(B)/test/iptv_test: $(B)/test/iptv_test.o $(B)/modules/iptv/m3u.o
	$(CXX) -o $@ $^

$(B)/test/waipu_test: $(B)/test/waipu_test.o $(B)/modules/waiputv/waipu.o
	$(CXX) -o $@ $^ $(JSONCPP_LIBS)

$(B)/test/lists_test: $(B)/test/lists_test.o $(B)/modules/listupdate/lists.o
	$(CXX) -o $@ $^ $(JSONCPP_LIBS)

$(B)/test/frontpanel_test: $(B)/test/frontpanel_test.o
	$(CXX) -o $@ $^

$(B)/test/multiboot_test: $(B)/test/multiboot_test.o $(B)/modules/multiboot/slots.o
	$(CXX) -o $@ $^

$(B)/test/meta_test: $(B)/test/meta_test.o $(B)/modules/metadata/match.o $(B)/modules/metadata/cache.o $(B)/lib/storage.o
	$(CXX) -o $@ $^ $(JSONCPP_LIBS)

$(B)/test/logos_test: $(B)/test/logos_test.o $(B)/modules/logos/names.o
	$(CXX) -o $@ $^

$(B)/test/ait_test: $(B)/test/ait_test.o $(B)/modules/ait/aitparse.o $(B)/lib/eit.o
	$(CXX) -o $@ $^

$(B)/test/videomode_test: $(B)/test/videomode_test.o $(B)/modules/system/videomode.o
	$(CXX) -o $@ $^

$(B)/test/ci_test: $(B)/test/ci_test.o $(B)/modules/ca-ci/en50221.o $(B)/modules/ca-ci/ciplus.o
	$(CXX) -o $@ $^ -lcrypto

# includes ciplus.cpp
$(B)/test/ciplus_test: $(B)/test/ciplus_test.o $(B)/modules/ca-ci/en50221.o
	$(CXX) -o $@ $^ -lcrypto

$(B)/test/routes_test: $(B)/test/routes_test.o
	$(CXX) -o $@ $^

$(B)/test/spectrum_test: $(B)/test/spectrum_test.o $(B)/modules/player/spectrum.o
	$(CXX) -o $@ $^

# the channels module from its .so, as evod loads it
$(B)/test/channels_test: $(B)/test/channels_test.o $(CORE_OBJS) $(B)/modules/channels.so
	$(CXX) -rdynamic -o $@ $(B)/test/channels_test.o $(CORE_OBJS) $(JSONCPP_LIBS) $(MHD_LIBS) -ldl -lpthread

test: $(TESTS)
	@echo "== core"; $(B)/test/core_test $(B)/modules
	@echo "== sec"; $(B)/test/sec_test
	@echo "== fbc"; $(B)/test/fbc_test
	@echo "== devices"; $(B)/test/devices_test
	@echo "== dvb"; $(B)/test/dvb_test
	@echo "== epg"; $(B)/test/epg_test
	@echo "== ca"; $(B)/test/ca_test
	@echo "== iptv"; $(B)/test/iptv_test
	@echo "== waipu"; $(B)/test/waipu_test
	@echo "== lists"; $(B)/test/lists_test
	@echo "== multiboot"; $(B)/test/multiboot_test
	@echo "== frontpanel"; $(B)/test/frontpanel_test
	@echo "== meta"; $(B)/test/meta_test
	@echo "== logos"; $(B)/test/logos_test
	@echo "== ait"; $(B)/test/ait_test
	@echo "== videomode"; $(B)/test/videomode_test
	@echo "== spectrum"; $(B)/test/spectrum_test
	@echo "== channels"; $(B)/test/channels_test $(B)/modules
	@echo "== ci"; $(B)/test/ci_test
	@echo "== ciplus"; $(B)/test/ciplus_test
	@echo "== routes"; $(B)/test/routes_test ..

clean:
	rm -rf $(B)

.PHONY: all install test clean
