#!/bin/sh
# Compiles the Nano sketch for the PC with stand-in Arduino headers and runs the probe tests.
set -e
cd "$(dirname "$0")"
g++ -std=c++17 -Wall -Wno-unused-variable -I. -o /tmp/eec_sim_test sim_test.cpp
/tmp/eec_sim_test
