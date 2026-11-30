ifeq ($(OS),Windows_NT)
    PLATFORM := windows
else
    UNAME_S := $(shell uname -s)
    ifeq ($(UNAME_S),Linux)
        PLATFORM := linux
    else ifeq ($(UNAME_S),Darwin)
        PLATFORM := macos
    endif
endif

ifeq ($(PLATFORM),windows)
    EXE   := .exe
	CC=F:\.nuget\dd\llvm.22.1.2-ubi03\tools\bin\clang++.exe	
else
    EXE   :=
	CC=clang++
endif

ifeq ($(DEBUG), 1)
OPTIM=-g
else
OPTIM=-O2
endif

#PROFILE=-fno-omit-frame-pointer -g
PROFILE=

.PHONY=all clean perf bin

bin:
	mkdir -p bin

bin/index.o: src/index.cpp src/index.h | bin
	${CC} ${OPTIM} ${PROFILE} -std=c++20 -c src/index.cpp -o bin/index.o

bin/tindex$(EXE): src/tindex.cpp bin/index.o | bin
	${CC} ${OPTIM} ${PROFILE} -std=c++20 src/tindex.cpp bin/index.o -o bin/tindex$(EXE)

bin/tsearch$(EXE): src/tsearch.cpp bin/index.o | bin
	${CC} ${OPTIM} ${PROFILE} -std=c++20 src/tsearch.cpp bin/index.o -o bin/tsearch$(EXE)

bin/tservice$(EXE): src/tservice.cpp bin/index.o | bin
	${CC} ${OPTIM} ${PROFILE} -std=c++20 src/tservice.cpp bin/index.o -o bin/tservice$(EXE)

perf: tindex
	perf record -F 999 -g -- bin/tindex -o .tindex `find ../linux/ -name *.c`

clean:
	rm -rf bin/index.o bin/tindex$(EXE) bin/tsearch$(EXE) bin/tservice$(EXE) .tindex perf.data perf.data.old

all: bin/tsearch$(EXE) bin/tindex$(EXE) bin/tservice$(EXE)
