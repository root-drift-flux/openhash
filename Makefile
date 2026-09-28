CC ?= gcc
CFLAGS ?= -std=c11 -Wall -Wextra -Wpedantic -g
TARGET = openhash
TEST_TARGET = test_hashmap
OBJS = hashmap.o main.o
TEST_OBJS = hashmap.o tests/test_hashmap.o

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^

hashmap.o: hashmap.c hashmap.h
	$(CC) $(CFLAGS) -c -o $@ $<

main.o: main.c hashmap.h
	$(CC) $(CFLAGS) -c -o $@ $<

tests/test_hashmap.o: tests/test_hashmap.c hashmap.h
	$(CC) $(CFLAGS) -I. -c -o $@ $<

$(TEST_TARGET): $(TEST_OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^

test: $(TEST_TARGET)
	./$(TEST_TARGET)

memcheck: $(TEST_TARGET)
	valgrind --leak-check=full --error-exitcode=1 ./$(TEST_TARGET)

sanitize:
	$(MAKE) clean
	$(MAKE) CFLAGS="-std=c11 -Wall -Wextra -Wpedantic -g -fsanitize=address,undefined" \
		LDFLAGS="-fsanitize=address,undefined" test
	$(MAKE) clean

clean:
	rm -f $(TARGET) $(OBJS) $(TEST_TARGET) $(TEST_OBJS)

.PHONY: all test memcheck sanitize clean
