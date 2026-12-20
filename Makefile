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

.PHONY: fisher flash ota check clean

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

clean:
	rm -rf build fw/fisher/src/creds.h
