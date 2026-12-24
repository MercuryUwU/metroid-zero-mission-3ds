#!/bin/bash
# build.sh zm|fs  -> CIA + 3dsx from a pristine copy of the checkout
set -e
export DEVKITPRO=/home/user/img/opt/devkitpro DEVKITARM=/home/user/img/opt/devkitpro/devkitARM
export PATH=$PATH:$DEVKITPRO/tools/bin:$DEVKITARM/bin:/home/user/tools/Project_CTR/makerom/bin:/home/user/tools/bannertool/build
g=$1; G=$([ $g = zm ] && echo MZM || echo MF)
S=/home/user/src/kalasyan_metroid-$g-recomp; W=/home/user/work/$g
if [ ! -d $W ] || [ -n "$CLEAN" ]; then rm -rf $W; mkdir -p $W; (cd $S && tar cf - --exclude=./build-hl --exclude=./.git .) | tar xf - -C $W
python3 /home/user/gba3ds/apply.py $W; else cp -u /home/user/gba3ds/platform/3ds/* $W/platform/3ds/; fi
cd $W
cmake -B build-3ds -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/3DS.cmake -DCMAKE_BUILD_TYPE=Release -D${G}_REGION=us -D${G}_HOST=3ds > build-cfg.log 2>&1 || { tail -30 build-cfg.log; exit 1; }
ninja -C build-3ds -k 20 > build.log 2>&1 || { grep -E "error|undefined|warning: impl" build.log | head -40; tail -5 build.log; exit 1; }
grep -E "warning" build.log | head; ls -la build-3ds/*.cia build-3ds/*.3dsx
