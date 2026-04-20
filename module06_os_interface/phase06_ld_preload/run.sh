#!/bin/bash
set -e
echo "Building malloc hook and test app..."
g++ -shared -fPIC -O2 malloc_hook.cpp -o malloc_hook.so -ldl
g++ -O2 test_app.cpp -o test_app
echo ""
echo "Running WITHOUT hook:"
./test_app
echo ""
echo "Running WITH LD_PRELOAD hook:"
LD_PRELOAD=./malloc_hook.so ./test_app
