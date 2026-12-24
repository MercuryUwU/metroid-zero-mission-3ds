#!/bin/bash
g=$1; G=$([ $g = zm ] && echo MZM || echo MF); l=${G,,}
cd /home/user/work/$g
cmake -B build-m32 -G Ninja -DCMAKE_BUILD_TYPE=Release -D${G}_REGION=us -D${G}_HOST=headless "-DCMAKE_C_FLAGS=-m32 -malign-data=abi -O1 -msse2 -mfpmath=sse -isystem /usr/include/x86_64-linux-gnu -fsanitize=alignment -fsanitize-recover=alignment" -DCMAKE_EXE_LINKER_FLAGS="-m32 -fsanitize=alignment" > m32-cfg.log 2>&1 || tail -20 m32-cfg.log
ninja -j2 -C build-m32 ${l}_headless > m32.log 2>&1 || { grep -E "error|undefined" m32.log | head; tail -3 m32.log; }
ls -la build-m32/*_headless
