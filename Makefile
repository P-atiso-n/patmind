CC      = gcc
CFLAGS  = -O2 -Wall -std=c11
# ncursesw = wide-character ncurses (UTF-8 / Cyrillic support)
LDFLAGS = -lncursesw -lm -lncurses -ltinfow
TARGET  = patmind
SRC     = patmind.c

all: $(TARGET)

$(TARGET): $(SRC)
	$(CC) $(CFLAGS) -o $(TARGET) $(SRC) $(LDFLAGS)

clean:
	rm -f $(TARGET)

install: $(TARGET)
	install -m 755 $(TARGET) /usr/local/bin/$(TARGET)

.PHONY: all clean install
