#include "storage/safe_file.h"

#include <cstdio>
#include <sys/stat.h>
#include <unistd.h>

namespace abarth::storage {
namespace {
void tmp_of(const char* path, char* out, size_t n) { std::snprintf(out, n, "%s.tmp", path); }
bool exists(const char* p) {
    struct stat st;
    return stat(p, &st) == 0;
}
}  // namespace

bool writeFileAtomic(const char* path, const void* data, size_t len) {
    char tmp[96];
    tmp_of(path, tmp, sizeof(tmp));
    FILE* f = std::fopen(tmp, "wb");
    if (!f) return false;
    bool ok = std::fwrite(data, 1, len, f) == len;
    ok = std::fflush(f) == 0 && ok;
    ok = fsync(fileno(f)) == 0 && ok;
    ok = std::fclose(f) == 0 && ok;
    if (!ok) {
        unlink(tmp);
        return false;
    }
    unlink(path);   // FatFs: rename non sovrascrive
    return rename(tmp, path) == 0;
}

bool readFileExact(const char* path, void* buf, size_t len) {
    if (!exists(path)) {
        char tmp[96];
        tmp_of(path, tmp, sizeof(tmp));
        if (!exists(tmp) || rename(tmp, path) != 0) return false;
    }
    FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    const bool ok = std::fread(buf, 1, len, f) == len;
    std::fclose(f);
    return ok;
}

}  // namespace abarth::storage
