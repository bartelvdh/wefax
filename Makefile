CC=gcc
###CFLAGS=-O -Wall
CFLAGS=-O3 -Wall
LDLIBS=-lsdrplay_api -lpthread -lz -lm

all: contiqw

clean:
	rm -f *.o dumpiqw contiqw makepng makepng2 makepng3 offset stub test_symb_to_png
wav.o: wav.c wav.h
	$(CC) -c wav.c
dumpiqw.o: dumpiqw.c
	$(CC) $(CFLAGS) -c dumpiqw.c
contiqw.o: contiqw.c symb_to_png.h iq_to_symb.h
	$(CC) $(CFLAGS) -c contiqw.c
spng.o: spng.c spng.h
	$(CC) $(CFLAGS) -c spng.c
makepnglink.o: makepnglink.c spng.h
	$(CC) $(CFLAGS) -c makepnglink.c
dumpiqw: dumpiqw.o wav.o makepnglink.o spng.o
	$(CC) $(CFLAGS) dumpiqw.o wav.o makepnglink.o spng.o -o dumpiqw  $(LDLIBS)
contiqw: contiqw.o iq_to_symb.o symb_to_png.o spng.o
	$(CC) $(CFLAGS) contiqw.o iq_to_symb.o symb_to_png.o spng.o -o contiqw $(LDLIBS)
test_symb_to_png: test_symb_to_png.c symb_to_png.o spng.o
	$(CC) $(CFLAGS) test_symb_to_png.c symb_to_png.o spng.o -o test_symb_to_png -lz -lm
test: test_symb_to_png
	./test_symb_to_png
makepng2.o: makepng2.c
	$(CC) -c makepng2.c
makepng2: makepng2.o spng.o
	$(CC) makepng2.o spng.o -o makepng2 -lm -lz
makepng3.o: makepng3.c
	$(CC) -c makepng3.c
makepng3: makepng3.o spng.o
	$(CC) makepng3.o spng.o -o makepng3 -lm -lz
makepng.o: makepng.c
	$(CC) -c makepng.c
makepng: makepng.o spng.o
	$(CC) makepng.o spng.o -o makepng -lm -lz
iq_to_symb.o: iq_to_symb.c iq_to_symb.h
	$(CC) $(CFLAGS) -c iq_to_symb.c
symb_to_png.o: symb_to_png.c symb_to_png.h spng.h
	$(CC) $(CFLAGS) -c symb_to_png.c
