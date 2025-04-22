TARGET = pignoufs
CC = gcc
CCFLAGS = -g -Wall -Wextra -std=gnu11

OBJS = main.o $(TARGET).o sha1.o

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CCFLAGS) -o $@ $^

%.o: %.c
	$(CC) $(CCFLAGS) -c $<

clean:
	@echo "supprime tout ce qui n'est pas du code ou utile pour celui-ci (dont le conteneur)"
	rm -rf *.o *.fs $(TARGET) test_sha1

sha1:
	rm -rf test_sha1
	$(CC) -o test_sha1 test_sha1.c sha1.c
	./test_sha1

exemple: $(TARGET)
	./pignoufs mkfs conteneur.fs 20 100
	@echo " "
	./pignoufs cp conteneur.fs test_pignoufs.txt //fichier_test
	@echo " "
	./pignoufs ls conteneur.fs
	@echo " "
	./pignoufs df conteneur.fs
	@echo " "
	./pignoufs afficher_superbloc conteneur.fs
	@echo " "
	./pignoufs rm conteneur.fs //fichier_test
	@echo " "
	./pignoufs ls conteneur.fs
