CXX = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -Werror -O2 -I./include
TARGET = bin/server

SRCDIR = src
INCDIR = include
OBJDIR = obj
BINDIR = bin

.PHONY: clean rebuild

SRCS = $(wildcard $(SRCDIR)/*.cpp)
OBJS = $(SRCS:$(SRCDIR)/%.cpp=$(OBJDIR)/%.o)

$(OBJDIR) $(BINDIR):
	mkdir -p $@

$(TARGET): $(OBJS) $(BINDIR)
	$(CXX) $(OBJS) -o $(TARGET)

$(OBJDIR)/%.o: $(SRCDIR)/%.cpp $(OBJDIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -rf $(OBJDIR)/*.o $(TARGET)

rebuild: clean $(TARGET)