CXX ?= c++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Isrc

.PHONY: test host device clean

test: vnds-test
	./vnds-test

vnds-test: src/vnds.cpp tests/vnds_test.cpp src/vnds.hpp
	$(CXX) $(CXXFLAGS) -o $@ src/vnds.cpp tests/vnds_test.cpp

host: vnds-host

vnds-host: src/vnds.cpp src/main.cpp src/vnds.hpp
	$(CXX) $(CXXFLAGS) -o $@ src/vnds.cpp src/main.cpp

device: bananaosONS

bananaosONS: src/vnds.cpp src/main.cpp src/display_linux.cpp src/vnds.hpp
	$(CXX) $(CXXFLAGS) -DWITH_DEVICE $(shell pkg-config --cflags libdrm freetype2 libpng) -DHAVE_PNG \
		-o $@ src/vnds.cpp src/main.cpp src/display_linux.cpp \
		$(shell pkg-config --libs libdrm freetype2 libpng)

clean:
	rm -f vnds-test vnds-host bananaosONS
