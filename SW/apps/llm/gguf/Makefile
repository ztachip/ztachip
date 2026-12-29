TARGET = quant 
LIBS=-lm -lstdc++
CC=g++
CPPFLAGS += -DQUANTIZER
CFLAGS= \
-O3 \
-Wall \
-Wno-unused-function \
-Wno-strict-aliasing \
-Wno-format-overflow \
-fpermissive \
-fno-strict-aliasing \
-I.

OBJ = quant.o gguf.o ../../../base/zuf.o

%.o: %.cpp
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

%.o: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(TARGET) : $(OBJ)
	$(CC) -o $@ $^ $(CFLAGS) $(LIBS)

all: $(TARGET) 

clean:
	rm -f $(OBJ) $(TARGET) 
