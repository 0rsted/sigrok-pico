# Pico logic analyzer with CYD front end - build entry points.
# Run 'make help' for the list of targets.

PICO_MOUNT ?= /run/media/$(USER)/RPI-RP2
PICO_PORT  ?= /dev/ttyACM0
CYD_PORT   ?= /dev/ttyUSB0
TEST_DIR   := build/test

.PHONY: help deps pico pico-flash cyd cyd-flash cyd-monitor cyd-menuconfig \
        cyd-clean test pulseview serial-access diagnose clean

help: ## Show this help
	@grep -E '^[a-z-]+:.*## ' $(MAKEFILE_LIST) | \
	  awk -F':.*## ' '{printf "  %-16s %s\n", $$1, $$2}'
	@echo
	@echo "  Variables: PICO_MOUNT=$(PICO_MOUNT)"
	@echo "             PICO_PORT=$(PICO_PORT)  CYD_PORT=$(CYD_PORT)"

deps: ## Install Fedora build dependencies (dnf, uses sudo)
	bash scripts/install-deps-fedora.sh

pico: ## Build the Pico firmware -> out/sigrok-pico-cyd.uf2
	bash scripts/build-pico.sh

pico-flash: ## Copy the firmware to a Pico in BOOTSEL mode (PICO_MOUNT=...)
	bash scripts/flash-pico.sh "$(PICO_MOUNT)"

cyd: ## Build the CYD app (fetches ESP-IDF on first run)
	bash scripts/build-cyd.sh build

cyd-flash: ## Flash the CYD app (CYD_PORT=...)
	bash scripts/build-cyd.sh flash "$(CYD_PORT)"

cyd-monitor: ## Show the CYD log output (CYD_PORT=..., exit with Ctrl+])
	bash scripts/build-cyd.sh monitor "$(CYD_PORT)"

cyd-menuconfig: ## Change CYD app settings (display type, UART pins, baud)
	bash scripts/build-cyd.sh menuconfig

cyd-clean: ## Remove the CYD build directory
	bash scripts/build-cyd.sh clean

test: ## Run the stream decoder test on this computer
	@mkdir -p $(TEST_DIR)
	cc -std=c11 -O2 -Wall -Wextra -Werror -o $(TEST_DIR)/test_srdecode \
	  cyd_app/test/test_srdecode.c cyd_app/main/srdecode.c
	$(TEST_DIR)/test_srdecode

pulseview: ## Install PulseView + sigrok-cli AppImages for this user
	bash fedora/install-pulseview.sh

serial-access: ## Grant desktop access to the Pico serial port (PICO_PORT=...)
	bash fedora/serial-access.sh "$(PICO_PORT)"

diagnose: ## Check sigrok-cli and scan the Pico (PICO_PORT=...)
	bash fedora/diagnose.sh "$(PICO_PORT)"

clean: ## Remove firmware and test build output
	rm -rf build/pico build/test out
