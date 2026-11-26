CC ?= cc
WARN = -std=c23 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion
CXXWARN = -std=c++17 -Wall -Wextra -Wpedantic

.PHONY: test test-portability bench clean

test: test.c test_header_only.c ht.h
	$(CC) $(WARN) -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -o test_asan test.c
	./test_asan
	$(CC) $(WARN) -O2 -o test_opt test.c
	./test_opt
	$(CC) $(WARN) -O2 -DHT_NO_SIMD -o test_scalar test.c
	./test_scalar
	$(CC) $(WARN) -O2 -o test_header_only test_header_only.c
	./test_header_only

test-portability: test.c test_header_only.c ht.h
	clang $(WARN) -O2 -o test_port test.c && ./test_port
	clang $(WARN) -O2 -o test_port test_header_only.c && ./test_port
	g++ $(CXXWARN) -O2 -x c++ -o test_port test.c && ./test_port
	g++ $(CXXWARN) -O2 -x c++ -o test_port test_header_only.c && ./test_port
	clang++ $(CXXWARN) -O2 -x c++ -o test_port test.c && ./test_port
	clang++ $(CXXWARN) -O2 -x c++ -o test_port test_header_only.c && ./test_port
	x86_64-w64-mingw32-gcc $(WARN) -O2 -o test_port.exe test.c
	x86_64-w64-mingw32-gcc $(WARN) -O2 -o test_port.exe test_header_only.c
	rm -f test_port test_port.exe

bench: bench.c ht.h
	$(CC) -std=gnu23 -O3 -march=native -DNDEBUG -o bench bench.c
	./bench

clean:
	rm -f test_asan test_opt test_scalar test_header_only bench test_port test_port.exe
