"""B13: exercise the real write loop with controlled short and interrupted writes."""
from common import check, section

check('B13 WriteAll respects the remaining length and stops on zero progress', r'''
#include <algorithm>
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <string>
#include <unistd.h>
#include "utils.h"

static size_t limit;
static int calls;
static bool stop, fail;
static ssize_t controlled_write(int fd, const void *buf, size_t count) {
    assert(++calls < 20);
    if (fail && calls > 1) {errno=ENOSPC; return -1;}
    if (stop && calls > 1) {
        errno = EINTR; // A successful zero-byte write may leave stale errno.
        return 0;
    }
    if (calls == 2) {
        errno = EINTR;
        return -1;
    }
    return write(fd, buf, std::min(count, limit));
}

#define write controlled_write
''' + section('utils/src/utils.cpp', 'size_t WriteAll(', 'size_t ReadAll(') + r'''
#undef write

void test(size_t bytes, size_t block, size_t max_write, bool stall = false) {
    std::string input(bytes, 'x');
    if (bytes) input.back() = 'z';
    input.append(bytes, '!'); // Safe padding also makes excess output visible.
    FILE *f = tmpfile();
    assert(f);
    int fd = fileno(f);
    calls = 0;
    limit = max_write;
    stop = stall;
    size_t expected = (stall || fail) ? max_write : bytes;
    assert(WriteAll(fd, input.data(), bytes, block) == expected);
    if (stall) assert(errno == EIO);
    if (fail) assert(errno == ENOSPC);
    assert(lseek(fd, 0, SEEK_END) == static_cast<off_t>(expected));
    assert(lseek(fd, 0, SEEK_SET) == 0);
    std::string actual(expected, ' ');
    assert(read(fd, actual.data(), expected) == static_cast<ssize_t>(expected));
    assert(actual == input.substr(0, expected));
    assert(fclose(f) == 0);
}

int main() {
    test(6, 6, 3);
    test(6, 6, 3, true);
    fail=true;
    test(6, 6, 3);
    fail=false;
    test(5, 4, 4);
    test(1048577, 1048576, 1048576);
    test(7, size_t(-1), 3);
    test(8, 4, 4);
    test(7, 4, 2, true);
    test(0, 4, 4);
}
''')
