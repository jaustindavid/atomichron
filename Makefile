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
# The board comes from the device header: a line `#define MARTEN_BOARD
# XIAO_ESP32C3` (any arduino-esp32 board id) selects it; without one the
# XIAO ESP32-C6 is assumed.
MARTEN_BOARD = $(or $(shell sed -nE 's/^\#define[[:space:]]+MARTEN_BOARD[[:space:]]+([A-Za-z0-9_]+).*/\1/p' devices/$(DEVICE).h 2>/dev/null),XIAO_ESP32C6)
MARTEN_FQBN ?= esp32:esp32:$(MARTEN_BOARD)
# DIAG=1 builds the time-source comparison instead of a clock (see
# timeDiag in marten.ino).
MARTEN_DIAG  = $(if $(DIAG),--build-property compiler.cpp.extra_flags=-DMARTEN_TIME_DIAG)
MARTEN_DIR   = build/marten-$(DEVICE)/marten
MARTEN_OUT   = build/marten-$(DEVICE)/out
SHARED_SRC   = Stra2us.h Stra2us.cpp hmac_sha256.h hmac_sha256.cpp sha256.h sha256.cpp wx.h face29.h

# The stepper (mechanical) clock is also a Photon 2 build. Its Stra2us and
# crypto sources are the same files fisher uses, copied in at build time
# (the copies are git-ignored) so there is one version of each.
#
#   make stepper       DEVICE=florence_fisher            compile
#   make flash-stepper DEVICE=florence_fisher            compile + flash over USB
#   make ota-stepper   DEVICE=florence_fisher            compile + flash over Wi-Fi
STEPPER_BIN = build/stepper-$(DEVICE).bin

.PHONY: fisher flash ota marten flash-marten stepper flash-stepper ota-stepper check clean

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
	@rm -rf $(MARTEN_DIR)
	@mkdir -p $(MARTEN_DIR)
	cp fw/marten/marten.ino fw/marten/*.h $(MARTEN_DIR)/
	cd fw/fisher/src && cp $(SHARED_SRC) $(CURDIR)/$(MARTEN_DIR)/
	cp devices/$(DEVICE).h $(MARTEN_DIR)/creds.h
	$(ARDUINO_CLI) compile --fqbn $(MARTEN_FQBN) $(MARTEN_DIAG) --build-path $(MARTEN_OUT) $(MARTEN_DIR)

flash-marten: marten
	@test -n "$(PORT)" || { echo "usage: make flash-marten DEVICE=<name> PORT=/dev/cu.usbmodemXXXX"; exit 1; }
	$(ARDUINO_CLI) upload --fqbn $(MARTEN_FQBN) -p $(PORT) --input-dir $(MARTEN_OUT) $(MARTEN_DIR)

stepper: check
	@mkdir -p build
	cd fw/fisher/src && cp $(SHARED_SRC) $(CURDIR)/fw/stepper/src/
	cp devices/$(DEVICE).h fw/stepper/src/creds.h
	$(PARTICLE) compile p2 fw/stepper --saveTo $(STEPPER_BIN)

flash-stepper: stepper
	$(PARTICLE) flash --local $(STEPPER_BIN)

ota-stepper: stepper
	$(PARTICLE) flash $(DEVICE) $(STEPPER_BIN)

clean:
	rm -rf build fw/fisher/src/creds.h fw/stepper/src/creds.h
	cd fw/stepper/src && rm -f $(SHARED_SRC)
