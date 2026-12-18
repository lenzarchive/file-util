#include <EnvPathUtil.h>

#include <stdexcept>
#include <cstring>
#include <climits>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <direct.h>
#include <io.h>
#else
#include <unistd.h>
#include <pwd.h>
#endif

#ifdef __APPLE__
#include <sys/param.h>
#include <mach-o/dyld.h>
#endif

#ifdef _WIN32
static const char kPathSep = ';';
static bool isSlash(char c) { return c == '/' || c == '\\'; }
static bool isAbsPath(const char* p, size_t len) { return len > 0 && (isSlash(p[0]) || (len > 1 && p[1] == ':')); }
static bool canExec(std::string& f) {
    if (access(f.c_str(), 0) == 0)
        return true;
    std::string e = f + ".exe";
    if (access(e.c_str(), 0) == 0) {
        f = std::move(e);
        return true;
    }
    return false;
}
#else
static const char kPathSep = ':';
static bool isSlash(char c) { return c == '/'; }
static bool isAbsPath(const char* p, size_t len) { return len > 0 && p[0] == '/'; }
static bool canExec(std::string& f) { return access(f.c_str(), X_OK) == 0; }
#endif

std::string EnvPathUtil::getAppDir() {
#ifdef _WIN32
    std::vector<char> wbuf(32768);
    DWORD wsize = GetModuleFileNameA(nullptr, wbuf.data(), (DWORD) wbuf.size());
    if (wsize == 0 || wsize >= wbuf.size())
        return std::string();
    std::string wpath(wbuf.data(), wsize);
    for (auto& c : wpath)
        if (c == '\\')
            c = '/';
    auto wi = wpath.rfind('/');
    if (wi != std::string::npos)
        wpath.resize(wi);
    return wpath;
#else
#ifdef __APPLE__
    char buf[MAXPATHLEN];
    char tbuf[MAXPATHLEN];
    uint32_t size = sizeof(tbuf) - 1;
    if (_NSGetExecutablePath(tbuf, &size) || size <= 0)
        return std::string();
    if (!realpath(tbuf, buf))
        return std::string();
    size = strlen(buf);
#else
    char buf[PATH_MAX];
    ssize_t size = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (size <= 0)
        return std::string();
#endif
    buf[size] = '\0';
    char* dirs = strrchr(buf, '/');
    if (dirs != nullptr)
        dirs[0] = '\0';
    return std::string(buf);
#endif
}

std::string EnvPathUtil::getWorkingDir() {
#ifdef _WIN32
    char _cwd[4096];
    if (_getcwd(_cwd, sizeof(_cwd)) == nullptr)
        return std::string();
    std::string wcwd(_cwd);
    for (auto& c : wcwd)
        if (c == '\\')
            c = '/';
    return wcwd;
#else
    char _cwd[256];
    getcwd(_cwd, 256);
    return std::string(_cwd);
#endif
}

std::string EnvPathUtil::getHomeDir() {
#ifdef _WIN32
    char* wenv = getenv("USERPROFILE");
    if (wenv == nullptr)
        wenv = getenv("HOME");
    if (wenv == nullptr)
        throw std::runtime_error("USERPROFILE not set");
    std::string wret(wenv);
    for (auto& c : wret)
        if (c == '\\')
            c = '/';
    return wret;
#else
    char* env = getenv("HOME");
    if (env != nullptr)
        return env;

    struct passwd pwd;
    long int bufsize = sysconf(_SC_GETPW_R_SIZE_MAX);
    if (bufsize == -1)
        bufsize = 16384;
    char* buf = new char[bufsize];
    struct passwd *result;
    getpwuid_r(getuid(), &pwd, buf, (size_t) bufsize, &result);
    if (result == nullptr) {
        delete[] buf;
        throw std::runtime_error("getpwuid failed");
    }
    std::string ret(result->pw_dir);
    delete[] buf;
    return ret;
#endif
}

#ifndef __APPLE__
std::string EnvPathUtil::getDataHome() {
#ifdef _WIN32
    char* wenv = getenv("LOCALAPPDATA");
    std::string wret = wenv != nullptr ? std::string(wenv) : getHomeDir() + "/AppData/Local";
    for (auto& c : wret)
        if (c == '\\')
            c = '/';
    return wret;
#else
    char* env = getenv("XDG_DATA_HOME");
    if (env != nullptr)
        return env;
    return getHomeDir() + "/.local/share";
#endif
}
#endif

bool EnvPathUtil::findInPath(std::string const& what, std::string& result, const char* path, const char* cwd) {
    if (path == nullptr) {
        path = getenv("PATH");
        if (path == nullptr || strlen(path) == 0)
            path = "/bin:/usr/bin";
    }
    size_t cwdLen = cwd == nullptr ? 0 : strlen(cwd);
    bool willAppendSlashCwd = cwdLen == 0 ? false : !isSlash(cwd[cwdLen -1]);
    size_t cwdWithSlashLen = cwdLen + (willAppendSlashCwd ? 1 : 0);

    std::string buf;
    while (path != nullptr) {
        const char* pathn = strchr(path, kPathSep);
        size_t len = (pathn - path);
        if (pathn == nullptr)
            len = strlen(path);
        bool willPrefixWithCwd = len == 0 || !isAbsPath(path, len);
        bool willReplaceWithDot = len == 0 && cwdLen == 0;
        bool willAppendSlash = (willReplaceWithDot ? true : (len != 0 && !isSlash(path[len - 1])));
        buf.resize((willPrefixWithCwd ? cwdWithSlashLen : 0) + (willReplaceWithDot ? 1 : len) +
                           (willAppendSlash ? 1 : 0) + what.size());
        size_t o = 0;
        if (willPrefixWithCwd) {
            memcpy(&buf[o], cwd, cwdLen);
            o += cwdLen;
            if (willAppendSlashCwd)
                buf[o++] = '/';
        }
        if (willReplaceWithDot) {
            buf[o++] = '.';
        } else {
            memcpy(&buf[o], path, len);
            o += len;
        }
        if (willAppendSlash)
            buf[o++] = '/';
        memcpy(&buf[o], what.data(), what.size());
        if (canExec(buf)) {
            result = std::move(buf);
            return true;
        }
        path = pathn;
        if (path)
            path++;
    }
    return false;
}
