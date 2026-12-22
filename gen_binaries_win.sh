###
# Build package with binaries for Windows
###

set -e # stop with an error if a step fails

# Ensure the target distribution directory exists before copying
mkdir -p build/Release/dist

# i686 (32-bit) and x86_64 (64-bit)
for bits in 32 64; do
    [ $bits = 32 ] && arch=i686 || arch=x86_64
    mkdir -p build-mingw-$bits
    cd build-mingw-$bits
    cmake -DTOOLCHAIN_PREFIX=$arch-w64-mingw32 \
          -DCMAKE_TOOLCHAIN_FILE=../cmake/modules/set_toolchain.cmake \
          -DCMAKE_SYSTEM_PROCESSOR=$arch \
          ..
    make package
    cp dist/*.zip ../build/Release/dist || sudo cp dist/*.zip ../build/Release/dist
    make clean
    cd ..
done
