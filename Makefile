CC      = gcc
CFLAGS  = -O2 -std=c11 -Wall -Wextra
TARGET  = ultragrep
SRC     = ultragrep.c

.PHONY: all clean install test

all: $(TARGET)

$(TARGET): $(SRC)
	$(CC) $(CFLAGS) -o $(TARGET) $(SRC) -lm

# Debug build
debug: $(SRC)
	$(CC) -g -std=c11 -o $(TARGET)_debug $(SRC) -lm

# Install to /usr/local/bin (Linux)
install: $(TARGET)
	cp $(TARGET) /usr/local/bin/$(TARGET)
	@echo "Installed to /usr/local/bin/$(TARGET)"

# Uninstall
uninstall:
	rm -f /usr/local/bin/$(TARGET)

# Run tests
test: $(TARGET)
	@echo "Running ultragrep tests..."
	@mkdir -p testfiles
	@echo -e "int main() {\n    // TODO: fix this\n    char *p = malloc(64);\n    return 0;\n}" > testfiles/test.c
	@./$(TARGET) -r --no-color "TODO" testfiles/ && echo "PASS: basic search"
	@./$(TARGET) -r -i --no-color "MALLOC" testfiles/ && echo "PASS: case insensitive"
	@./$(TARGET) -r --type=c --no-color "TODO" testfiles/ && echo "PASS: extension filter"
	@./$(TARGET) -r --fuzzy --no-color "mloc" testfiles/ && echo "PASS: fuzzy match"
	@rm -rf testfiles
	@echo "All tests passed!"

clean:
	rm -f $(TARGET) $(TARGET)_debug
	rm -rf testfiles
