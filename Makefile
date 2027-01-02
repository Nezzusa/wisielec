CXX ?= g++
CXXFLAGS ?= -std=c++17 -Wall -Wextra -O2 -pedantic

TARGET := wisielec-server
SRC := src/server.cpp src/rooms.cpp src/protocol.cpp
OBJ := $(SRC:.cpp=.o)

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $^

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<

clean:
	rm -f $(OBJ) $(TARGET)

.PHONY: all clean
