TARGET = pignoufs
CC = gcc
CCFLAGS = -g -Wall -Wextra -std=gnu11

OBJS = main.o $(TARGET).o sha1.o

.PHONY: all clean sha1 exemple

all: $(TARGET) corrupt

$(TARGET): $(OBJS)
	$(CC) $(CCFLAGS) -o $@ $^ -pthread

%.o: %.c
	$(CC) $(CCFLAGS) -c $<

corrupt: corrupt.c
	$(CC) $(CCFLAGS) -o corrupt corrupt.c

clean:
	@echo "supprime tout ce qui n'est pas du code ou utile pour celui-ci (dont le conteneur)"
	rm -rf *.o *.fs $(TARGET) test_sha1 fichier_indirection_*.bin corrupt

sha1:
	rm -rf test_sha1
	$(CC) -o test_sha1 test_sha1.c sha1.c
	./test_sha1

# Génère les fichiers de test lourds
fichier_indirection_simple.bin:
	dd if=/dev/urandom of=$@ bs=1M count=4

fichier_indirection_double.bin:
	dd if=/dev/urandom of=$@ bs=1M count=8

exemple: $(TARGET)
	@./test_exemple.sh
