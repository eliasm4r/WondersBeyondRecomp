// The rest of the program expects rename() to replace a file, as it does everywhere else. The Switch refuses when the
// target exists, so settings and saves could be written once and never again. Linked with --wrap=rename.
#include <cerrno>
#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

extern "C" int __real_rename(const char* from, const char* to);

extern "C" int __wrap_rename(const char* from, const char* to) {
    if (__real_rename(from, to) == 0) {
        return 0;
    }
    int error = errno;
    struct stat source {};
    struct stat target {};
    if (stat(from, &source) != 0 || stat(to, &target) != 0 || !S_ISREG(source.st_mode) || !S_ISREG(target.st_mode) || std::string(from) == to) {
        errno = error;
        return -1;
    }
    // The old file is moved aside first, so a crash or a full card never leaves neither version.
    std::string aside = std::string(to) + ".replaced";
    unlink(aside.c_str());
    if (__real_rename(to, aside.c_str()) != 0) {
        return -1;
    }
    if (__real_rename(from, to) != 0) {
        error = errno;
        __real_rename(aside.c_str(), to);
        errno = error;
        return -1;
    }
    unlink(aside.c_str());
    return 0;
}
