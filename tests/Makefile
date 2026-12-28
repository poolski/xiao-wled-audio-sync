# Host tests for the Arduino-free parts of the firmware.
SRC_DIR  := ../xiao_audiosync
CXX      ?= c++
ARDUINOJSON ?= $(HOME)/Documents/Arduino/libraries/ArduinoJson/src
CXXFLAGS := -std=c++17 -O1 -Wall -Wextra -I$(SRC_DIR) -Iwled_ref -I$(ARDUINOJSON)
# Arduino-free sources of the firmware that the tests link against.
PURE_SRCS := $(wildcard $(addprefix $(SRC_DIR)/,eq.cpp audio_dsp.cpp fft_int.cpp settings.cpp net_policy.cpp calibrator.cpp wled_info.cpp ha_mqtt.cpp))
TESTS    := $(patsubst %.cpp,bin/%,$(wildcard test_*.cpp))

.PHONY: test clean
test: $(TESTS)
	@set -e; for t in $(TESTS); do ./$$t; done

bin/%: %.cpp $(PURE_SRCS) $(wildcard $(SRC_DIR)/*.h) check.h
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) -o $@ $< $(PURE_SRCS)

clean:
	rm -rf bin
