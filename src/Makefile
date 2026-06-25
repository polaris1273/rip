CC      = gcc
CFLAGS  = -Wall -Wextra -g -O2
OBJS    = main.o config.o init.o route.o rip.o neighbor.o console.o
TARGET  = router

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^

%.o: %.c types.h
	$(CC) $(CFLAGS) -c $<

.PHONY: clean
clean:
	rm -f $(TARGET) *.o
