// Goose compiler — other processes (process.h), over subprocess.h. This is
// the one translation unit besides main.cpp, kept apart so that the platform
// headers it needs stay out of the compiler's.

#include "includes.h"
#include "utils.h"
#include "process.h"
#include "progress.h"
#include <signal.h>

#ifdef _MSC_VER
    #pragma warning(push, 0)
#endif
#include "subprocess.h"
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

#ifdef _WIN32
    #define WIN32_LEAN_AND_MEAN
    #define NOMINMAX
    #include <windows.h>
    #include <climits>
    #include <io.h>
#else
    #include <unistd.h>
    #ifdef __linux__
        #include <sys/syscall.h>
    #endif
    #include <dlfcn.h>
    #include <fcntl.h>
    #include <sys/file.h>
    #include <sys/stat.h>
    #include <sys/wait.h>
    #include <spawn.h>
    #include <poll.h>
    #ifdef __APPLE__
        #include <crt_externs.h>
    #else
        extern char **environ;
    #endif
#endif

namespace goose {

bool IsReparsePoint(const filesystem::path &path) {
#ifdef _WIN32
    auto attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    (void)path;
    return false;
#endif
}

std::error_code PublishNewFile(const filesystem::path &from, const filesystem::path &to) {
#ifdef _WIN32
    if (!MoveFileExW(from.c_str(), to.c_str(), 0)) return { (int)GetLastError(), std::system_category() };
    return {};
#else
    #if defined(__APPLE__)
        if (renamex_np(from.c_str(), to.c_str(), RENAME_EXCL) == 0) return {};
        if (errno != ENOTSUP && errno != EINVAL) return { errno, std::generic_category() };
    #elif defined(__linux__) && defined(SYS_renameat2)
        constexpr unsigned no_replace = 1; // Linux RENAME_NOREPLACE.
        if (syscall(SYS_renameat2, AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), no_replace) == 0) return {};
        if (errno != ENOSYS && errno != EINVAL && errno != EOPNOTSUPP) return { errno, std::generic_category() };
    #endif
    std::error_code ec;
    filesystem::create_hard_link(from, to, ec);
    return ec;
#endif
}

int64_t WorkerClockNs() {
    #ifdef _WIN32
        LARGE_INTEGER f, c;
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&c);
        return (int64_t)((double)c.QuadPart * (1000000000.0 / (double)f.QuadPart));
    #else
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        return int64_t(ts.tv_sec) * 1000000000 + ts.tv_nsec;
    #endif
}

static auto WorkerDeadline(const WorkerOptions &opts) {
    auto now = chrono::steady_clock::now();
    return opts.deadline_ns ? now + chrono::nanoseconds(opts.deadline_ns - WorkerClockNs()) :
                              now + opts.timeout;
}

static bool bounded_tools;
static size_t tool_budget, tool_limit;
void BoundToolOutput(size_t limit) { bounded_tools = true; tool_budget = tool_limit = limit; }
bool ToolOutputBounded() { return bounded_tools; }
size_t ToolOutputLimit() { return tool_limit; }

ProcessResult RunProcess(const vector<string> &argv, const string &cwd, bool echo) {
    ProcessResult r;
    vector<const char *> args;
    for (auto &a : argv) args.push_back(a.c_str());
    args.push_back(nullptr);
    // Everything the program prints comes back through one pipe, in order,
    // which is also what keeps it from filling the other one while this
    // process reads the first. Async mode is what makes the output readable
    // as it comes rather than only after the exit.
    auto options = subprocess_option_combined_stdout_stderr | subprocess_option_inherit_environment |
                   subprocess_option_search_user_path | subprocess_option_enable_async |
                   subprocess_option_no_window;
    subprocess_s p;
    if (subprocess_create_ex(args.data(), options, nullptr, cwd.empty() ? nullptr : cwd.c_str(),
                             &p)) {
        // subprocess.h leaves the reason in GetLastError on Windows, in
        // errno elsewhere.
        auto what = cat("cannot start ", argv.empty() ? string("(nothing)") : argv[0]);
        #ifdef _WIN32
            r.output = cat(what, " (Windows error ", (unsigned)GetLastError(), ")");
        #else
            r.output = cat(what, ": ", strerror(errno));
        #endif
        return r;
    }
    r.started = true;
    // No input is sent. Give the child EOF before reading its output, since
    // it may wait for input before it prints anything or exits.
    fclose(p.stdin_file);
    p.stdin_file = nullptr;
    char buf[4096];
    auto drain_end = chrono::steady_clock::time_point::max();
    #ifndef _WIN32
        auto fd = fileno(p.stdout_file);
        if (bounded_tools && fcntl(fd, F_SETFL, O_NONBLOCK) < 0) {
            r.output = "cannot make build tool output nonblocking";
            subprocess_terminate(&p);
            subprocess_join(&p, nullptr);
            subprocess_destroy(&p);
            return r;
        }
    #endif
    for (;;) {
        unsigned n = 0;
        if (bounded_tools) {
            auto now = chrono::steady_clock::now();
            if (now >= drain_end) break;
            #ifdef _WIN32
                if (drain_end == chrono::steady_clock::time_point::max() &&
                    WaitForSingleObject((HANDLE)p.hProcess, 0) == WAIT_OBJECT_0)
                    drain_end = now + chrono::milliseconds(100);
                auto pipe = (HANDLE)_get_osfhandle(_fileno(p.stdout_file));
                DWORD avail = 0;
                if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &avail, nullptr)) break;
                if (avail) n = subprocess_read_stdout(&p, buf, min<DWORD>(avail, sizeof buf));
                else {
                    if (WaitForSingleObject((HANDLE)p.hProcess, 5) == WAIT_OBJECT_0) break;
                    continue;
                }
            #else
                if (drain_end == chrono::steady_clock::time_point::max()) {
                    siginfo_t info {};
                    if (!waitid(P_PID, (id_t)p.child, &info, WEXITED | WNOHANG | WNOWAIT) && info.si_pid)
                        drain_end = now + chrono::milliseconds(100);
                }
                auto k = read(fd, buf, sizeof buf);
                if (k < 0 && (errno == EAGAIN || errno == EINTR)) {
                    if (drain_end != chrono::steady_clock::time_point::max()) break;
                    pollfd ready { fd, POLLIN, 0 };
                    poll(&ready, 1, 5);
                    continue;
                }
                if (k > 0) n = (unsigned)k;
            #endif
        } else n = subprocess_read_stdout(&p, buf, sizeof buf);
        if (!n) break;
        auto keep = size_t(n);
        if (bounded_tools) {
            keep = min({ keep, TEST_STREAM_LIMIT - r.output.size(), tool_budget });
            tool_budget -= keep;
            r.omitted += n - keep;
        }
        r.output.append(buf, keep);
        if (echo) fwrite(buf, 1, keep, stderr);
        if (!bounded_tools) ProgressOutput(buf, n);
    }
    int code = -1;
    if (subprocess_join(&p, &code)) code = -1;
    subprocess_destroy(&p);
    r.code = code;
    return r;
}

static bool IsFile(const string &path) {
    #ifdef _WIN32
        auto attr = GetFileAttributesA(path.c_str());
        return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
    #else
        // A directory one may search is X_OK too.
        struct stat st;
        return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) &&
               access(path.c_str(), X_OK) == 0;
    #endif
}

string FindOnPath(const string &name, const char *path) {
    if (name.find_first_of("/\\") != string::npos) return IsFile(name) ? name : "";
    vector<string> exts = { "" };
    #ifdef _WIN32
        constexpr char sep = ';';
        if (name.find('.') == string::npos) {
            auto pathext = getenv("PATHEXT");
            string list = pathext ? pathext : ".COM;.EXE;.BAT;.CMD";
            for (size_t i = 0; i < list.size();) {
                auto end = list.find(';', i);
                if (end == string::npos) end = list.size();
                auto ext = list.substr(i, end - i);
                for (auto &c : ext) c = (char)tolower((unsigned char)c);
                if (!ext.empty()) exts.push_back(ext);
                i = end + 1;
            }
        }
    #else
        constexpr char sep = ':';
    #endif
    if (!path) path = getenv("PATH");
    if (!path) return "";
    string dirs = path;
    for (size_t i = 0; i <= dirs.size();) {
        auto end = dirs.find(sep, i);
        if (end == string::npos) end = dirs.size();
        auto dir = dirs.substr(i, end - i);
        i = end + 1;
        if (dir.empty()) continue;
        for (auto &ext : exts) {
            #ifdef _WIN32
                const char *slash = "\\";
            #else
                const char *slash = "/";
            #endif
            auto cand = cat(dir, dir.back() == '/' || dir.back() == '\\' ? "" : slash, name, ext);
            if (IsFile(cand)) return cand;
        }
    }
    return "";
}

void SetEnvVar(const string &name, const string &value) {
    #ifdef _WIN32
        // Both the C runtime's copy, which getenv reads, and the process's
        // own block, which a started process inherits.
        _putenv_s(name.c_str(), value.c_str());
        SetEnvironmentVariableA(name.c_str(), value.c_str());
    #else
        setenv(name.c_str(), value.c_str(), 1);
    #endif
}

#ifdef _WIN32
namespace {
wstring WorkerWide(const string &s) {
    if (s.empty()) return {};
    if (s.size() > INT_MAX) { SetLastError(ERROR_INVALID_PARAMETER); return {}; }
    auto n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0);
    if (!n) return {};
    wstring out(n, 0);
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), out.data(), n)) return {};
    return out;
}

bool WorkerEnvOrdinalLess(const wstring &a, const wstring &b) {
    return CompareStringOrdinal(a.data(), (int)a.size(), b.data(), (int)b.size(), TRUE) == CSTR_LESS_THAN;
}
} // namespace
#endif

bool WorkerEnvKeyLess::operator()(const string &a, const string &b) const {
#ifdef _WIN32
    auto wide_a = WorkerWide(a), wide_b = WorkerWide(b);
    // Keep undecodable names distinct until worker setup can report the error.
    if (wide_a.empty() || wide_b.empty()) {
        if (wide_a.empty() != wide_b.empty()) return wide_a.empty();
        return a < b;
    }
    return WorkerEnvOrdinalLess(wide_a, wide_b);
#else
    return a < b;
#endif
}

bool ApplyWorkerEnvironment(const WorkerEnv &env) {
    for (auto &[key, value] : env) {
        #ifdef _WIN32
            auto wide_key = WorkerWide(key), wide_value = value ? WorkerWide(*value) : wstring();
            if (wide_key.empty() || (value && !value->empty() && wide_value.empty())) return false;
            // Keep the CRT view in sync. Setting the OS value separately also
            // preserves empty values, which the CRT treats as unsets.
            if (_wputenv_s(wide_key.c_str(), wide_value.c_str())) return false;
            if (!SetEnvironmentVariableW(wide_key.c_str(), value ? wide_value.c_str() : nullptr) &&
                (value || GetLastError() != ERROR_ENVVAR_NOT_FOUND)) return false;
        #else
            if (value ? setenv(key.c_str(), value->c_str(), 1) : unsetenv(key.c_str())) return false;
        #endif
    }
    return true;
}

static volatile sig_atomic_t worker_interrupted;
static void WorkerSignal(int) { worker_interrupted = 1; }
void InstallWorkerInterruptHandler() { signal(SIGINT, WorkerSignal); }
bool WorkerInterrupted() { return worker_interrupted != 0; }

#ifdef _WIN32
namespace {
struct WorkerHandle {
    HANDLE value = nullptr;
    ~WorkerHandle() { close(); }
    void close() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); value = nullptr; }
};

bool BuildWorkerEnvironmentBlock(const WorkerEnv &overlays, wstring &envblock) {
    map<wstring, wstring, decltype(&WorkerEnvOrdinalLess)> env(WorkerEnvOrdinalLess);
    auto block = GetEnvironmentStringsW();
    if (!block) return false;
    for (auto at = block; *at; at += wcslen(at) + 1) {
        wstring s(at);
        auto eq = s.find(L'=', 1);
        if (eq != wstring::npos) env[s.substr(0, eq)] = s.substr(eq + 1);
    }
    FreeEnvironmentStringsW(block);
    for (auto &[k, v] : overlays) {
        auto key = WorkerWide(k);
        if (key.empty()) return false;
        if (v) {
            auto value = WorkerWide(*v);
            if (!v->empty() && value.empty()) return false;
            env[key] = std::move(value);
        } else env.erase(key);
    }
    for (auto &[k, v] : env) { envblock += k + L'=' + v; envblock += L'\0'; }
    if (envblock.empty()) envblock += L'\0';
    envblock += L'\0';
    return true;
}

wstring WorkerQuote(const wstring &s) {
    wstring out = L"\"";
    size_t slash = 0;
    for (auto c : s) {
        if (c == L'\\') { slash++; continue; }
        out.append(c == L'"' ? slash * 2 + 1 : slash, L'\\');
        slash = 0;
        out += c;
    }
    out.append(slash * 2, L'\\');
    return out + L'"';
}
} // namespace

WorkerResult RunWorker(const vector<string> &argv, const WorkerOptions &opts,
                       const function<void(int, string_view)> &output) {
    auto deadline = WorkerDeadline(opts);
    auto fail = [](const char *what) -> WorkerResult {
        return { WorkerResult::failed_to_start, 0, cat(what, " (Windows error ", GetLastError(), ")") };
    };
    if (WorkerInterrupted()) return { WorkerResult::interrupted };
    wstring envblock;
    if (!BuildWorkerEnvironmentBlock(opts.env, envblock)) return fail("cannot apply worker environment");
    SECURITY_ATTRIBUTES sa { sizeof sa, nullptr, TRUE };
    WorkerHandle job { CreateJobObjectW(nullptr, nullptr) }, read[2], write[2], input, process, thread;
    if (!job.value) return fail("cannot create worker job");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof limits))
        return fail("cannot configure worker job");
    for (int i = 0; i < 2; i++)
        if (!CreatePipe(&read[i].value, &write[i].value, &sa, 0) ||
            !SetHandleInformation(read[i].value, HANDLE_FLAG_INHERIT, 0)) return fail("cannot open worker pipe");
    auto path = opts.input.empty() ? L"NUL" : WorkerWide(opts.input);
    input.value = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, &sa, OPEN_EXISTING, 0, nullptr);
    if (input.value == INVALID_HANDLE_VALUE) return fail("cannot open worker input");
    HANDLE handles[] = { input.value, write[0].value, write[1].value };
    STARTUPINFOEXW si {};
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = handles[0];
    si.StartupInfo.hStdOutput = handles[1];
    si.StartupInfo.hStdError = handles[2];
    SIZE_T space = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &space);
    vector<uint8_t> attrs(space);
    si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrs.data());
    if (!InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &space)) return fail("cannot initialize worker attributes");
    if (!UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                   handles, sizeof handles, nullptr, nullptr)) {
        auto r = fail("cannot set worker handles");
        DeleteProcThreadAttributeList(si.lpAttributeList);
        return r;
    }
    wstring cmd;
    for (auto &a : argv) { if (!cmd.empty()) cmd += L' '; cmd += WorkerQuote(WorkerWide(a)); }
    auto cwd = WorkerWide(opts.cwd);
    PROCESS_INFORMATION pi {};
    auto created = CreateProcessW(WorkerWide(argv[0]).c_str(), cmd.data(), nullptr, nullptr, TRUE,
                                  CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT |
                                  EXTENDED_STARTUPINFO_PRESENT, envblock.data(),
                                  cwd.empty() ? nullptr : cwd.c_str(), &si.StartupInfo, &pi);
    auto error = GetLastError();
    DeleteProcThreadAttributeList(si.lpAttributeList);
    if (!created) { SetLastError(error); return fail("cannot start worker"); }
    process.value = pi.hProcess;
    thread.value = pi.hThread;
    if (!AssignProcessToJobObject(job.value, process.value) || ResumeThread(thread.value) == DWORD(-1)) {
        auto r = fail("cannot supervise worker");
        TerminateProcess(process.value, 2);
        WaitForSingleObject(process.value, INFINITE);
        return r;
    }
    input.close();
    for (auto &h : write) h.close();
    WorkerResult r;
    bool done = false;
    auto drain_end = deadline;
    for (;;) {
        auto now = chrono::steady_clock::now();
        if (!done) {
            if (WorkerInterrupted()) r.state = WorkerResult::interrupted;
            else if (now >= deadline) r.state = WorkerResult::timed_out;
            else if (WaitForSingleObject(process.value, 0) == WAIT_OBJECT_0) {
                DWORD status = 0;
                GetExitCodeProcess(process.value, &status);
                r.status = status;
                r.state = status >= 0xc0000000u ? WorkerResult::crashed : WorkerResult::exited;
            }
            if (r.state != WorkerResult::failed_to_start) {
                TerminateJobObject(job.value, 2);
                done = true;
                drain_end = now + chrono::milliseconds(250);
            }
        }
        bool data = false;
        for (int i = 0; i < 2; i++) {
            if (!read[i].value) continue;
            DWORD bytes = 0;
            if (!PeekNamedPipe(read[i].value, nullptr, 0, nullptr, &bytes, nullptr)) { read[i].close(); continue; }
            char buf[16384];
            if (bytes && ReadFile(read[i].value, buf, min<DWORD>(bytes, sizeof buf), &bytes, nullptr) && bytes) {
                data = true;
                output(i, string_view(buf, bytes));
            }
        }
        if (done && ((!read[0].value && !read[1].value) || now >= drain_end)) break;
        if (!data) Sleep(5);
    }
    WaitForSingleObject(process.value, INFINITE);
    return r;
}
#else
namespace {
struct WorkerFd {
    int value = -1;
    ~WorkerFd() { close(); }
    void close() { if (value >= 0) ::close(value); value = -1; }
};

static bool WorkerPipe(WorkerFd &read, WorkerFd &write) {
    int fds[2];
    if (pipe(fds)) return false;
    read.value = fds[0]; write.value = fds[1];
    return fcntl(read.value, F_SETFD, FD_CLOEXEC) == 0 &&
           fcntl(write.value, F_SETFD, FD_CLOEXEC) == 0 &&
           fcntl(read.value, F_SETFL, O_NONBLOCK) == 0;
}
} // namespace

WorkerResult RunWorker(const vector<string> &argv, const WorkerOptions &opts,
                       const function<void(int, string_view)> &output) {
    auto deadline = WorkerDeadline(opts);
    if (WorkerInterrupted()) return { WorkerResult::interrupted };
    auto fail = [](const char *what, int error) -> WorkerResult {
        return { WorkerResult::failed_to_start, 0, cat(what, ": ", strerror(error)) };
    };
    WorkerFd read[2], write[2], input;
    // Serialize descriptor creation with spawning, including on macOS which
    // has no pipe2(O_CLOEXEC). No other coordinator code spawns children.
    static mutex spawn_lock;
    pid_t pid;
    {
        lock_guard guard(spawn_lock);
        if (!WorkerPipe(read[0], write[0]) || !WorkerPipe(read[1], write[1]))
            return fail("cannot open worker pipe", errno);
        input.value = open(opts.input.empty() ? "/dev/null" : opts.input.c_str(), O_RDONLY | O_CLOEXEC);
        if (input.value < 0) return fail("cannot open worker input", errno);
        posix_spawn_file_actions_t actions;
        posix_spawnattr_t attr;
        auto error = posix_spawn_file_actions_init(&actions);
        if (error) return fail("cannot initialize worker descriptors", error);
        error = posix_spawnattr_init(&attr);
        if (error) {
            posix_spawn_file_actions_destroy(&actions);
            return fail("cannot initialize worker attributes", error);
        }
        error = posix_spawn_file_actions_adddup2(&actions, input.value, 0);
        if (!error) error = posix_spawn_file_actions_adddup2(&actions, write[0].value, 1);
        if (!error) error = posix_spawn_file_actions_adddup2(&actions, write[1].value, 2);
        if (!error && !opts.cwd.empty()) error = posix_spawn_file_actions_addchdir_np(&actions, opts.cwd.c_str());
        if (!error) error = posix_spawnattr_setpgroup(&attr, 0);
        if (!error) error = posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
        vector<char *> av, ep;
        for (auto &s : argv) av.push_back(const_cast<char *>(s.c_str()));
        av.push_back(nullptr);
        #ifdef __APPLE__
            auto inherited = *_NSGetEnviron();
        #else
            auto inherited = environ;
        #endif
        vector<string> assigned;
        for (auto at = inherited; *at; at++) {
            string_view s(*at);
            if (!opts.env.count(string(s.substr(0, s.find('='))))) ep.push_back(*at);
        }
        for (auto &[k, v] : opts.env) if (v) assigned.push_back(cat(k, '=', *v));
        for (auto &s : assigned) ep.push_back(s.data());
        ep.push_back(nullptr);
        if (!error) error = posix_spawn(&pid, av[0], &actions, &attr, av.data(), ep.data());
        posix_spawnattr_destroy(&attr);
        posix_spawn_file_actions_destroy(&actions);
        if (error) return fail("cannot start worker", error);
        for (auto &fd : write) fd.close();
        input.close();
    }
    auto drain_end = deadline;
    WorkerResult r;
    bool done = false;
    for (;;) {
        auto now = chrono::steady_clock::now();
        if (!done) {
            siginfo_t status {};
            if (WorkerInterrupted()) r.state = WorkerResult::interrupted;
            else if (now >= deadline) r.state = WorkerResult::timed_out;
            // Keep the leader unreaped until its group is killed, so the
            // operating system cannot reuse its identity in the interim.
            else if (waitid(P_PID, (id_t)pid, &status, WEXITED | WNOHANG | WNOWAIT) < 0) {
                if (errno != EINTR) { r = fail("cannot wait for worker", errno); done = true; }
            } else if (status.si_pid) {
                r.state = status.si_code == CLD_EXITED ? WorkerResult::exited : WorkerResult::crashed;
                r.status = (uint32_t)status.si_status;
            }
            if (done || r.state != WorkerResult::failed_to_start) {
                kill(-pid, SIGKILL);
                done = true;
                drain_end = now + chrono::milliseconds(250);
            }
        }
        if (done && ((read[0].value < 0 && read[1].value < 0) || now >= drain_end)) break;
        pollfd fds[2] = { { read[0].value, POLLIN, 0 }, { read[1].value, POLLIN, 0 } };
        if (poll(fds, 2, 5) <= 0) continue;
        for (int i = 0; i < 2; i++) {
            if (!fds[i].revents) continue;
            char buf[16384];
            auto n = ::read(fds[i].fd, buf, sizeof buf);
            if (n > 0) output(i, string_view(buf, (size_t)n));
            else if (!n || (errno != EAGAIN && errno != EINTR)) read[i].close();
        }
    }
    while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
    return r;
}
#endif

FileLock::FileLock(const string &path, const string &waiting) {
    ProgressStep step(waiting);
    #ifdef _WIN32
        auto h = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                             FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
        auto error = h == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
        if (h != INVALID_HANDLE_VALUE) {
            OVERLAPPED offset = {};
            if (LockFileEx(h, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &offset)) {
                handle = reinterpret_cast<intptr_t>(h);
                return;
            }
            error = GetLastError();
            CloseHandle(h);
        }
        throw CompileError { cat("cannot lock ", path, " (Windows error ", (unsigned)error, ")") };
    #else
        auto fd = open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0666);
        if (fd >= 0) {
            int result;
            do { result = flock(fd, LOCK_EX); } while (result < 0 && errno == EINTR);
            if (result == 0) {
                handle = fd;
                return;
            }
            auto error = errno;
            close(fd);
            errno = error;
        }
        throw CompileError { cat("cannot lock ", path, ": ", strerror(errno)) };
    #endif
}

FileLock::~FileLock() {
    #ifdef _WIN32
        CloseHandle(reinterpret_cast<HANDLE>(handle));
    #else
        close((int)handle);
    #endif
}

// The table's entry, as native.h's goose_symbols.c lays it out.
struct GooseSymbolEntry {
    const char *name;
    const void *addr;
};

bool LoadSharedSymbols(const string &path, vector<pair<string, const void *>> &out, string &err) {
    typedef const GooseSymbolEntry *(*TableFn)(void);
    TableFn table = nullptr;
    #ifdef _WIN32
        auto wide = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
        vector<wchar_t> wpath((size_t)wide + 1);
        MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wpath.data(), wide);
        auto h = LoadLibraryW(wpath.data());
        if (!h) {
            err = cat("cannot load ", path, " (Windows error ", (unsigned)GetLastError(), ")");
            return false;
        }
        table = (TableFn)GetProcAddress(h, "goose_symbols");
    #else
        auto h = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!h) {
            auto why = dlerror();
            err = cat("cannot load ", path, ": ", why ? why : "unknown error");
            return false;
        }
        table = (TableFn)dlsym(h, "goose_symbols");
    #endif
    if (!table) {
        err = cat(path, " has no goose_symbols table");
        return false;
    }
    for (auto e = table(); e->name; e++) out.emplace_back(e->name, e->addr);
    return true;
}

string MacSdkPath() {
    string sdk;
    #ifdef __APPLE__
        // As TinyCC finds the SDK's libraries (tccmacho.c's
        // tcc_add_macos_sdkpath): the SDK xcode-select made active, which
        // libxcselect knows without running xcrun.
        if (auto xcs = dlopen("libxcselect.dylib", RTLD_GLOBAL | RTLD_LAZY)) {
            auto f = (int (*)(unsigned, char **))dlsym(xcs, "xcselect_host_sdk_path");
            char *path = nullptr;
            if (f) f(1, &path);
            if (path) {
                sdk = path;
                free(path);
            }
        }
    #endif
    return sdk;
}

string CommandLineText(const vector<string> &argv) {
    string s;
    for (auto &a : argv) {
        if (!s.empty()) s += ' ';
        if (!a.empty() && a.find_first_of(" \t\"'&|<>^();$`\\*?[") == string::npos) {
            s += a;
            continue;
        }
        // Backslashes stand, as Windows paths are full of them and only a
        // quote needs the escape on either platform's reading.
        s += '"';
        for (auto c : a) {
            if (c == '"') s += '\\';
            s += c;
        }
        s += '"';
    }
    return s;
}

}  // namespace goose
