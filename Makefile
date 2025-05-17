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
	rm -rf *.o *.fs $(TARGET) test_sha1 fichier_indirection_*.bin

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
	@echo "ECHO ------- fichier_indirection_simple.bin fichier_indirection_double.bin"
	./pignoufs mkfs conteneur.fs 20 6000
	@echo " "
	./pignoufs cp conteneur.fs test_pignoufs.txt //test_simple
	@echo " "
	./pignoufs cp conteneur.fs //test_simple //test_simple_copie
	@echo " "
	./pignoufs sha1 conteneur.fs //test_simple_copie
	@echo " "
	./pignoufs ls conteneur.fs
	@echo " "
	./pignoufs df conteneur.fs
	@echo " "
	./pignoufs afficher_superbloc conteneur.fs
	@echo " "
	./pignoufs rm conteneur.fs //test_simple
	@echo " "
	./pignoufs sha1 conteneur.fs //test_simple_copie
	@echo " "
	./pignoufs ls conteneur.fs
	@echo " "

	./pignoufs chmod conteneur.fs //test_simple_copie -w
	@echo " "
	./pignoufs sha1 conteneur.fs //test_simple_copie
	@echo " "
	./pignoufs add conteneur.fs test_add.txt //test_simple_copie
	@echo " "
	./pignoufs sha1 conteneur.fs //test_simple_copie
	@echo " "
	./pignoufs chmod conteneur.fs //test_simple_copie +w
	@echo " "
	./pignoufs sha1 conteneur.fs //test_simple_copie
	@echo " "
	./pignoufs add conteneur.fs test_add.txt //test_simple_copie
	@echo " "
	./pignoufs sha1 conteneur.fs //test_simple_copie
	@echo " "
	
	@echo "\nPENSER A MAKE CLEAN (surtout avant de push) CAR LES FICHIER CREES POUR LE TEST SONT UN PEU LOURDS"