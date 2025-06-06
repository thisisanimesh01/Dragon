dragon: src/main.o src/lexer.o src/parser.o src/interpreter.o
	g++ -std=c++17 -o dragon src/main.o src/lexer.o src/parser.o src/interpreter.o

src/main.o: src/main.cpp src/lexer.h src/parser.h src/interpreter.h
	g++ -std=c++17 -Wall -c -o src/main.o src/main.cpp

src/lexer.o: src/lexer.cpp src/lexer.h
	g++ -std=c++17 -Wall -c -o src/lexer.o src/lexer.cpp

src/parser.o: src/parser.cpp src/parser.h
	g++ -std=c++17 -Wall -c -o src/parser.o src/parser.cpp

src/interpreter.o: src/interpreter.cpp src/interpreter.h
	g++ -std=c++17 -Wall -c -o src/interpreter.o src/interpreter.cpp

clean:
	rm -f dragon src/*.o
