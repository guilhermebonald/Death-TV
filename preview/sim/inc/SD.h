// Stand-in for the SD card: always empty.
#pragma once

#define FILE_READ "r"

class File {
public:
    operator bool() const { return false; }
    int available() { return 0; }
    int read() { return -1; }
    void close() {}
    const char* name() { return ""; }
    bool isDirectory() { return false; }
    File openNextFile() { return File(); }
};

struct SimSD {
    File open(const char*, const char* = FILE_READ) { return File(); }
};

extern SimSD SD;
