CC ?= cc
CFLAGS ?= -std=c11 -Wall -Wextra -Werror -O1 -g
SANITIZERS ?= -fsanitize=address,undefined -fno-omit-frame-pointer
BUILD_DIR ?= .build

.PHONY: test clean

test: $(BUILD_DIR)/video-double $(BUILD_DIR)/video-single $(BUILD_DIR)/video-kernel-pool $(BUILD_DIR)/shutdown $(BUILD_DIR)/pacing $(BUILD_DIR)/firmware $(BUILD_DIR)/startup $(BUILD_DIR)/conversion $(BUILD_DIR)/usb-recovery $(BUILD_DIR)/usb-start $(BUILD_DIR)/audio-backend $(BUILD_DIR)/config $(BUILD_DIR)/settings-oled $(BUILD_DIR)/settings-lcd $(BUILD_DIR)/audio-relay $(BUILD_DIR)/audio-route $(BUILD_DIR)/tai-config $(BUILD_DIR)/audio-ctl
	$(BUILD_DIR)/video-double
	$(BUILD_DIR)/video-single
	$(BUILD_DIR)/video-kernel-pool
	$(BUILD_DIR)/shutdown
	$(BUILD_DIR)/pacing
	$(BUILD_DIR)/firmware
	$(BUILD_DIR)/startup
	$(BUILD_DIR)/conversion
	$(BUILD_DIR)/usb-recovery
	$(BUILD_DIR)/usb-start
	$(BUILD_DIR)/audio-backend
	$(BUILD_DIR)/config
	$(BUILD_DIR)/settings-oled
	$(BUILD_DIR)/settings-lcd
	$(BUILD_DIR)/audio-relay
	$(BUILD_DIR)/audio-route
	$(BUILD_DIR)/tai-config
	$(BUILD_DIR)/audio-ctl
	@! grep -n 'uac_audio_start()' ../src/main.c || (echo 'SceUdcd callbacks must not call uac_audio_start() directly' && false)
	@echo 'audio ctl: callbacks only queue audio start/stop'

$(BUILD_DIR)/audio-ctl: test_audio_ctl.c ../src/audio_ctl_core.c ../include/audio_ctl_core.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -I../include test_audio_ctl.c ../src/audio_ctl_core.c -o $@

$(BUILD_DIR)/audio-route: test_audio_route.c ../src/audio_route.c ../include/audio_route.h stubs/taihen.h stubs/psp2kern/kernel/threadmgr/fast_mutex.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -pthread -Istubs -I../include test_audio_route.c -o $@

$(BUILD_DIR)/audio-relay: test_audio_relay.c ../src/audio_relay.c ../include/audio_relay.h ../include/firmware.h stubs/psp2kern/kernel/dmac.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -Istubs -I../include test_audio_relay.c ../src/audio_relay.c -o $@

$(BUILD_DIR)/config: test_config.c ../src/config.c ../include/config.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -I../include test_config.c ../src/config.c -o $@

$(BUILD_DIR)/settings-oled: test_settings.c ../src/config.c ../src/settings.c ../include/config.h ../include/settings.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -Istubs -I../include test_settings.c ../src/config.c ../src/settings.c -o $@

$(BUILD_DIR)/settings-lcd: test_settings.c ../src/config.c ../src/settings.c ../include/config.h ../include/settings.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -DTEST_LCD -Istubs -I../include test_settings.c ../src/config.c ../src/settings.c -o $@

$(BUILD_DIR)/usb-start.inc: ../src/main.c extract_capture.py | $(BUILD_DIR)
	python3 extract_capture.py --usb-start ../src/main.c $@

$(BUILD_DIR)/usb-start: test_usb_start.c $(BUILD_DIR)/usb-start.inc | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -I$(BUILD_DIR) test_usb_start.c -o $@

$(BUILD_DIR)/audio-backend.inc: ../src/audio.c extract_capture.py | $(BUILD_DIR)
	python3 extract_capture.py --audio-backend ../src/audio.c $@

$(BUILD_DIR)/audio-backend: test_audio_backend.c ../include/uac.h ../src/audio_route.c ../include/audio_route.h stubs/psp2kern/kernel/threadmgr/fast_mutex.h $(BUILD_DIR)/audio-backend.inc | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -pthread -Istubs -I../include -I$(BUILD_DIR) test_audio_backend.c -o $@

$(BUILD_DIR)/usb-recovery.inc: ../src/main.c extract_capture.py | $(BUILD_DIR)
	python3 extract_capture.py --usb-recovery ../src/main.c $@

$(BUILD_DIR)/usb-recovery: test_usb_recovery.c $(BUILD_DIR)/usb-recovery.inc | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -I$(BUILD_DIR) test_usb_recovery.c -o $@

$(BUILD_DIR)/conversion.inc: ../src/main.c extract_capture.py | $(BUILD_DIR)
	python3 extract_capture.py --conversion ../src/main.c $@

$(BUILD_DIR)/conversion: test_conversion.c $(BUILD_DIR)/conversion.inc | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -I$(BUILD_DIR) test_conversion.c -o $@

$(BUILD_DIR)/startup.inc: ../src/main.c extract_capture.py | $(BUILD_DIR)
	python3 extract_capture.py --startup ../src/main.c $@

$(BUILD_DIR)/startup: test_startup.c ../include/firmware_profiles.h $(BUILD_DIR)/startup.inc | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -Wno-unused-parameter -Istubs -I../include -I$(BUILD_DIR) test_startup.c -o $@

$(BUILD_DIR)/firmware: test_firmware.c ../src/firmware.c ../include/firmware.h ../include/firmware_profiles.h $(wildcard stubs/*.h stubs/psp2kern/*.h stubs/psp2kern/kernel/*.h) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -Istubs -I../include test_firmware.c ../src/firmware.c -o $@

$(BUILD_DIR):
	mkdir -p $@

$(BUILD_DIR)/capture.inc: ../src/main.c extract_capture.py | $(BUILD_DIR)
	python3 extract_capture.py ../src/main.c $@

$(BUILD_DIR)/shutdown.inc: ../src/main.c extract_capture.py | $(BUILD_DIR)
	python3 extract_capture.py --shutdown ../src/main.c $@

$(BUILD_DIR)/shutdown: test_shutdown.c $(BUILD_DIR)/shutdown.inc | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -Wno-unused-parameter -Istubs -I$(BUILD_DIR) test_shutdown.c -o $@

$(BUILD_DIR)/pacing.inc: ../src/main.c ../include/usb_descriptors.h extract_capture.py | $(BUILD_DIR)
	python3 extract_capture.py --pacing ../src/main.c $@

$(BUILD_DIR)/controls.inc: ../src/main.c extract_capture.py | $(BUILD_DIR)
	python3 extract_capture.py --controls ../src/main.c $@

$(BUILD_DIR)/pacing: test_pacing.c ../include/uvc.h $(BUILD_DIR)/pacing.inc $(BUILD_DIR)/controls.inc | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -Wno-unused-parameter -I../include -I$(BUILD_DIR) test_pacing.c -o $@

$(BUILD_DIR)/video-double: test_video.c ../src/video.c ../include/video.h ../include/uvc.h $(BUILD_DIR)/capture.inc $(wildcard stubs/*.h stubs/psp2kern/*.h stubs/psp2kern/kernel/*.h) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -Istubs -I../include -I$(BUILD_DIR) -DUVC_FRAMEBUFFER_COUNT=2 test_video.c ../src/video.c -o $@

$(BUILD_DIR)/video-single: test_video.c ../src/video.c ../include/video.h ../include/uvc.h $(BUILD_DIR)/capture.inc $(wildcard stubs/*.h stubs/psp2kern/*.h stubs/psp2kern/kernel/*.h) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -Istubs -I../include -I$(BUILD_DIR) -DUVC_FRAMEBUFFER_COUNT=1 test_video.c ../src/video.c -o $@

$(BUILD_DIR)/video-kernel-pool: test_video.c ../src/video.c ../include/video.h ../include/uvc.h $(BUILD_DIR)/capture.inc $(wildcard stubs/*.h stubs/psp2kern/*.h stubs/psp2kern/kernel/*.h) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -Istubs -I../include -I$(BUILD_DIR) -DUVC_FRAMEBUFFER_COUNT=1 -DUVC_VIDEO_KERNEL_POOL test_video.c ../src/video.c -o $@

clean:
	rm -rf $(BUILD_DIR)

# --- Vita Link fork tests ---------------------------------------------------
# test-vitalink-core needs no VitaSDK: it covers the input core, the shared
# protocol conformance vectors and the installer's config.txt editor.
# The descriptor tests need the real VitaSDK udcd.h, and skip without it.
VITASDK_INCLUDE ?= $(VITASDK)/arm-vita-eabi/include

.PHONY: test-vitalink test-vitalink-core

test-vitalink-core: $(BUILD_DIR)/vl-input $(BUILD_DIR)/vl-protocol $(BUILD_DIR)/vl-mirror
	$(BUILD_DIR)/vl-input
	$(BUILD_DIR)/vl-protocol
	$(BUILD_DIR)/vl-mirror

ifeq ($(wildcard $(VITASDK_INCLUDE)/psp2kern/udcd.h),)
test-vitalink: test-vitalink-core
	@echo "skip: descriptor tests need VitaSDK (no psp2kern/udcd.h under $(VITASDK_INCLUDE))"
else
test-vitalink: test-vitalink-core $(BUILD_DIR)/vl-desc $(BUILD_DIR)/vl-desc-bulk $(BUILD_DIR)/vl-desc-mirror
	$(BUILD_DIR)/vl-desc
	$(BUILD_DIR)/vl-desc-bulk
	$(BUILD_DIR)/vl-desc-mirror
endif

$(BUILD_DIR)/vl-input: test_vl_input.c ../src/vl_input_core.c ../include/vl_input_core.h ../include/vl_input_proto.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -I../include test_vl_input.c ../src/vl_input_core.c -o $@

$(BUILD_DIR)/protocol-vectors.inc: protocol-vectors.json gen_protocol_vectors.py | $(BUILD_DIR)
	python3 gen_protocol_vectors.py protocol-vectors.json $@

$(BUILD_DIR)/vl-protocol: test_vl_protocol.c ../src/vl_input_core.c ../include/vl_input_core.h ../include/vl_input_proto.h $(BUILD_DIR)/protocol-vectors.inc | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -I../include -I$(BUILD_DIR) test_vl_protocol.c ../src/vl_input_core.c -o $@

$(BUILD_DIR)/tai-config: test_tai_config.c ../src/tai_config.c ../include/tai_config.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -I../include test_tai_config.c ../src/tai_config.c -o $@

$(BUILD_DIR)/vl-mirror: test_vl_mirror.c ../src/vl_mirror_core.c ../include/vl_mirror_core.h ../include/vl_mirror_proto.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(SANITIZERS) -I../include test_vl_mirror.c ../src/vl_mirror_core.c -o $@

# Uses the real vitasdk udcd.h (after system headers) so the descriptor structs are exact.
$(BUILD_DIR)/vl-desc: test_vl_descriptors.c ../include/usb_descriptors.h | $(BUILD_DIR)
	$(CC) -std=gnu11 -Wall -Wno-unused-variable -Wno-unused-function -Wno-missing-braces $(SANITIZERS) -I../include -idirafter $(VITASDK_INCLUDE) test_vl_descriptors.c -o $@

$(BUILD_DIR)/vl-desc-bulk: test_vl_descriptors.c ../include/usb_descriptors.h | $(BUILD_DIR)
	$(CC) -std=gnu11 -Wall -Wno-unused-variable -Wno-unused-function -Wno-missing-braces $(SANITIZERS) -DVITALINK_INPUT_BULK -I../include -idirafter $(VITASDK_INCLUDE) test_vl_descriptors.c -o $@

# Mirror mode adds an alternate setting and one bulk endpoint to interface 4.
$(BUILD_DIR)/vl-desc-mirror: test_vl_descriptors.c ../include/usb_descriptors.h | $(BUILD_DIR)
	$(CC) -std=gnu11 -Wall -Wno-unused-variable -Wno-unused-function -Wno-missing-braces $(SANITIZERS) -DVITALINK_MIRROR -I../include -idirafter $(VITASDK_INCLUDE) test_vl_descriptors.c -o $@
