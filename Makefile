TARGET = pignoufs
CCFLAGS = -g -Wall -Wextra -std=gnu11

all : $(TARGET).o
	gcc -o $(TARGET) main.c $(TARGET).c
	@echo "on peut maintenant faire:"
	@echo " mkfs"
	@echo " ls"
	@echo " cp"
	@echo "EXEMPLE D'UTILISATION:"
	@echo "./pignoufs mkfs conteneur.fs 20 100"
	@echo "./pignoufs cp conteneur.fs test_pignoufs.txt //fichier_test"
	@echo "./pignoufs ls conteneur.fs"

clean : 
	@echo "supprime tout ce qui n'est pas du code ou utile pour celui-ci (dont le conteneur)"
	rm -rf *.o
	rm -rf *.fs