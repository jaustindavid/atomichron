# Build and flash atomichron clocks.
#
#   make fisher DEVICE=felix_fisher        compile
#   make flash  DEVICE=felix_fisher        compile + flash over USB
#   make ota    DEVICE=felix_fisher        compile + flash over Wi-Fi
#
# DEVICE names a header in devices/ (git-ignored; holds that clock's
# Stra2us secret). It is copied to fw/fisher/src/creds.h for the build, so
# only the one clock's secret goes to Particle's cloud compiler. A sleeping
# clock cannot be flashed: press RESET and flash within two minutes.

PARTICLE ?= particle
BIN       = build/fisher-$(DEVICE).bin

# ESP32 (marten) clocks build with arduino-cli. The sketch is assembled in
# build/ because arduino-cli wants <dir>/<dir>.ino with every source file
# beside it; the shared Stra2us and crypto sources are copied in from
# fw/fisher/src so both families compile the very same files.
#
#   make marten        DEVICE=monte_marten              compile
#   make flash-marten  DEVICE=monte_marten PORT=/dev/cu.usbmodemXXXX
#
# The board must be awake to accept an upload: within boot_awake_s of a
# RESET, or hold BOOT while plugging it in.
ARDUINO_CLI ?= arduino-cli
MARTEN_FQBN ?= esp32:esp32:XIAO_ESP32C6
MARTEN_DIR   = build/marten-$(DEVICE)/marten
MARTEN_OUT   = build/marten-$(DEVICE)/out
# A clock whose device header defines HAVE_XTAL32K gets the linker flag
# that lets fw/marten/xtal32k.c intercept the sleep-clock selection. The
# flag and the code must go together: the flag without the code fails to
# link, and the code without the flag is simply never called.
XTAL_FLAGS   = $(if $(shell grep -E '^\#define[[:space:]]+HAVE_XTAL32K' devices/$(DEVICE).h 2>/dev/null),--build-property "compiler.c.elf.extra_flags=-Wl$(comma)--wrap=rtc_clk_slow_src_set -Wl$(comma)--wrap=rtc_clk_32k_enable -Wl$(comma)--wrap=rtc_clk_32k_disable_external -Wl$(comma)--wrap=rtc_clk_cal")
comma       := ,
SHARED_SRC   = Stra2us.h Stra2us.cpp hmac_sha256.h hmac_sha256.cpp sha256.h sha256.cpp

.PHONY: fisher flash ota marten flash-marten check clean

check:
	@test -n "$(DEVICE)" || { echo "usage: make fisher DEVICE=<name>"; exit 1; }
	@test -f devices/$(DEVICE).h || { echo "no devices/$(DEVICE).h (copy devices/device_name.h)"; exit 1; }
	@! grep -q PASTE_SECRET_HERE devices/$(DEVICE).h || { echo "devices/$(DEVICE).h still has the placeholder secret"; exit 1; }

fisher: check
	@mkdir -p build
	cp devices/$(DEVICE).h fw/fisher/src/creds.h
	$(PARTICLE) compile p2 fw/fisher --saveTo $(BIN)

flash: fisher
	$(PARTICLE) flash --local $(BIN)

ota: fisher
	$(PARTICLE) flash $(DEVICE) $(BIN)

marten: check
	@! grep -q PASTE_WIFI devices/$(DEVICE).h || { echo "devices/$(DEVICE).h still has the placeholder Wi-Fi settings"; exit 1; }
	@mkdir -p $(MARTEN_DIR)
	cp fw/marten/marten.ino fw/marten/*.c $(MARTEN_DIR)/
	cd fw/fisher/src && cp $(SHARED_SRC) $(CURDIR)/$(MARTEN_DIR)/
	cp devices/$(DEVICE).h $(MARTEN_DIR)/creds.h
	$(ARDUINO_CLI) compile --fqbn $(MARTEN_FQBN) --build-path $(MARTEN_OUT) $(XTAL_FLAGS) $(MARTEN_DIR)

flash-marten: marten
	@test -n "$(PORT)" || { echo "usage: make flash-marten DEVICE=<name> PORT=/dev/cu.usbmodemXXXX"; exit 1; }
	$(ARDUINO_CLI) upload --fqbn $(MARTEN_FQBN) -p $(PORT) --input-dir $(MARTEN_OUT) $(MARTEN_DIR)

clean:
	rm -rf build fw/fisher/src/creds.h
