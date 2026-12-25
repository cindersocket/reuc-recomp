# Writes a file into a C++ source as a byte array: cmake -DOUT=x.cpp -DNAMESPACE=uc -DNAME=data -DFILE=a.bin -P embed_file.cmake
file(READ "${FILE}" bytes HEX)
string(REGEX REPLACE "(..)" "0x\\1," bytes "${bytes}")
file(WRITE "${OUT}" "#include <cstddef>\nnamespace ${NAMESPACE} {\nextern const unsigned char ${NAME}[] = {${bytes}};\nextern const size_t ${NAME}_size = sizeof ${NAME};\n}\n")
