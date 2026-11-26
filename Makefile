CXX=g++
CXXFLAGS=-std=c++17 -O2 -Wall -Wno-misleading-indentation

minitype: minitype.cpp
	$(CXX) $(CXXFLAGS) -o minitype minitype.cpp

run: minitype
	./minitype --serve 8080

clean:
	rm -f minitype
