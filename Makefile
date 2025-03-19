TARGET = pignoufs
CCFLAGS = -g -Wall -Wextra -std=gnu11

all : $(TARGET).o
	gcc -o $(TARGET) main.c $(TARGET).c
	./$(TARGET)

clean : 
	rm -rf *.o