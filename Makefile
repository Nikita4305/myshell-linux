CXX = g++
CXXFLAGS = -std=c++17 -O2 -Wall
TARGET = myshell
SRC = myshell.cpp

all: $(TARGET)

$(TARGET): $(SRC)
	$(CXX) $(CXXFLAGS) -o $(TARGET) $(SRC)

clean:
	rm -f $(TARGET)
