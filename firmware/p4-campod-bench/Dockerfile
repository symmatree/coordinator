# campod capture for the Olimex ESP32-P4-DevKit (README.md).
#
#   docker build -t p4-campod-bench .
#   docker run --rm -v "$PWD/out:/out" p4-campod-bench
#   # -> out/p4-campod-bench-rev3.bin, out/p4-campod-bench-rev-lt3.bin (merged images, flash at 0x0)
FROM espressif/idf:v6.1.1@sha256:2b4f966c37eaedc19542b0637a5f850b2eff9478d8e858192aa0073d92c2dc91

WORKDIR /project
COPY . .
RUN cc -Wall -Wextra -Werror -o /tmp/test_pps_lock test/test_pps_lock.c main/pps_lock.c -lm \
    && /tmp/test_pps_lock
RUN c++ -std=c++20 -Wall -Wextra -Wno-unused-parameter -Werror -o /tmp/test_stream_format \
        test/test_stream_format.cpp main/stream_format.cpp \
    && /tmp/test_stream_format
CMD ["./build.sh"]
