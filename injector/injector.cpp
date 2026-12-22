#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <linux/elf.h>
#include <linux/uio.h>
#include <sys/ptrace.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <unistd.h>
#include <string>

namespace {

bool ContainsCI(const std::string& haystack, const std::string& needle) {
    auto it = std::search(
        haystack.begin(), haystack.end(),
        needle.begin(), needle.end(),
        [](char a, char b) {
            return std::tolower(static_cast<unsigned char>(a)) ==
                   std::tolower(static_cast<unsigned char>(b));
        });
    return it != haystack.end();
}

pid_t FindPidByPkg(const char* query) {
    bool allDigits = true;
    for (const char* p = query; *p; ++p) {
        if (!isdigit(static_cast<unsigned char>(*p))) {
            allDigits = false;
            break;
        }
    }
    if (allDigits && *query) return static_cast<pid_t>(atoi(query));

    DIR* dir = opendir("/proc");
    if (!dir) return -1;
    pid_t found = -1;
    struct dirent* ent = nullptr;
    while ((ent = readdir(dir)) != nullptr) {
        if (ent->d_name[0] < '0' || ent->d_name[0] > '9') continue;
        pid_t pid = static_cast<pid_t>(atoi(ent->d_name));
        if (pid <= 0) continue;

        char path[64];
        snprintf(path, sizeof(path), "/proc/%d/cmdline", pid);
        int fd = open(path, O_RDONLY);
        if (fd < 0) continue;
        char buf[256]{};
        ssize_t n = read(fd, buf, sizeof(buf) - 1);
        close(fd);
        if (n <= 0) continue;

        if (ContainsCI(buf, query)) {
            found = pid;
            break;
        }
    }
    closedir(dir);
    return found;
}

uintptr_t FindModuleBase(pid_t pid, const char* modSubstr) {
    char path[64];
    if (pid <= 0) snprintf(path, sizeof(path), "/proc/self/maps");
    else snprintf(path, sizeof(path), "/proc/%d/maps", pid);

    FILE* f = fopen(path, "r");
    if (!f) return 0;
    char line[512];
    uintptr_t base = 0;
    while (fgets(line, sizeof(line), f)) {
        if (!strstr(line, modSubstr)) continue;
        uintptr_t start = 0;
        if (sscanf(line, "%lx-", &start) == 1) {
            if (base == 0 || start < base) base = start;
        }
    }
    fclose(f);
    return base;
}

uintptr_t ResolveRemoteSym(pid_t pid, const char* modName, void* localSym) {
    uintptr_t localBase = FindModuleBase(0, modName);
    uintptr_t remoteBase = FindModuleBase(pid, modName);
    if (!localBase || !remoteBase || !localSym) return 0;
    return remoteBase + (reinterpret_cast<uintptr_t>(localSym) - localBase);
}

bool GetRegs(pid_t pid, struct user_pt_regs& regs) {
    struct iovec iov{&regs, sizeof(regs)};
    return ptrace(PTRACE_GETREGSET, pid, NT_PRSTATUS, &iov) == 0;
}

bool SetRegs(pid_t pid, const struct user_pt_regs& regs) {
    struct iovec iov{const_cast<struct user_pt_regs*>(&regs), sizeof(regs)};
    return ptrace(PTRACE_SETREGSET, pid, NT_PRSTATUS, &iov) == 0;
}

void ClearSyscall(pid_t pid) {
    int sysno = -1;
    struct iovec iov{&sysno, sizeof(sysno)};
    ptrace(PTRACE_SETREGSET, pid, NT_ARM_SYSTEM_CALL, &iov);
}

bool WriteRemote(pid_t pid, uintptr_t addr, const void* data, size_t size) {
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/mem", pid);
    int fd = open(path, O_WRONLY);
    if (fd >= 0) {
        ssize_t n = pwrite64(fd, data, size, static_cast<off64_t>(addr));
        close(fd);
        if (n == static_cast<ssize_t>(size)) return true;
    }
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; i += sizeof(long)) {
        long word = 0;
        size_t chunk = std::min(sizeof(long), size - i);
        memcpy(&word, bytes + i, chunk);
        if (ptrace(PTRACE_POKETEXT, pid, reinterpret_cast<void*>(addr + i), word) != 0) {
            return false;
        }
    }
    return true;
}

bool CallRemote(pid_t pid, uintptr_t funcAddr, const uint64_t* args, int numArgs, uint64_t& retVal) {
    struct user_pt_regs regs{};
    if (!GetRegs(pid, regs)) return false;

    for (int i = 0; i < numArgs && i < 8; ++i) {
        regs.regs[i] = args[i];
    }
    regs.sp = (regs.sp - 0x500ULL) & ~0xFULL;
    regs.regs[30] = 0; // LR = 0 -> SIGSEGV trap on return
    regs.pc = funcAddr;
    regs.pstate &= ~0xFULL; // clear NZCV/mode bits safely, keep EL0t

    ClearSyscall(pid);
    if (!SetRegs(pid, regs)) {
        fprintf(stderr, "SetRegs failed: %s\n", strerror(errno));
        return false;
    }

    if (ptrace(PTRACE_CONT, pid, nullptr, nullptr) != 0) {
        fprintf(stderr, "PTRACE_CONT failed: %s\n", strerror(errno));
        return false;
    }

    int status = 0;
    while (waitpid(pid, &status, WUNTRACED) > 0) {
        if (WIFSTOPPED(status)) {
            int sig = WSTOPSIG(status);
            if (sig == SIGSEGV || sig == SIGTRAP || sig == SIGILL) {
                struct user_pt_regs outRegs{};
                if (GetRegs(pid, outRegs)) {
                    if (outRegs.pc == 0) {
                        retVal = outRegs.regs[0];
                        return true;
                    }
                    fprintf(stderr, "Remote fault sig=%d pc=0x%llx x0=0x%llx\n",
                            sig,
                            static_cast<unsigned long long>(outRegs.pc),
                            static_cast<unsigned long long>(outRegs.regs[0]));
                }
                return false;
            }
            ptrace(PTRACE_CONT, pid, nullptr, reinterpret_cast<void*>(static_cast<uintptr_t>(sig)));
        } else {
            fprintf(stderr, "waitpid unexpected status=0x%x\n", status);
            return false;
        }
    }
    return false;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <package_or_pid> <so_path>\n", argv[0]);
        return 1;
    }

    pid_t pid = FindPidByPkg(argv[1]);
    if (pid <= 0) {
        fprintf(stderr, "Process not found for query: %s\n", argv[1]);
        return 2;
    }
    printf("Target PID: %d\n", pid);

    const char* soPath = argv[2];
    uintptr_t remoteDlopen = ResolveRemoteSym(pid, "/libdl.so", reinterpret_cast<void*>(&dlopen));
    if (!remoteDlopen) {
        remoteDlopen = ResolveRemoteSym(pid, "libdl.so", reinterpret_cast<void*>(&dlopen));
    }
    if (!remoteDlopen) {
        fprintf(stderr, "Failed to resolve remote dlopen\n");
        return 3;
    }
    printf("Remote dlopen: 0x%lx\n", static_cast<unsigned long>(remoteDlopen));

    if (ptrace(PTRACE_ATTACH, pid, nullptr, nullptr) != 0) {
        fprintf(stderr, "PTRACE_ATTACH failed: %s\n", strerror(errno));
        return 4;
    }
    int status = 0;
    if (waitpid(pid, &status, WUNTRACED) <= 0) {
        ptrace(PTRACE_DETACH, pid, nullptr, nullptr);
        return 5;
    }

    struct user_pt_regs origRegs{};
    if (!GetRegs(pid, origRegs)) {
        ptrace(PTRACE_DETACH, pid, nullptr, nullptr);
        return 6;
    }

    bool ok = false;
    uintptr_t strAddr = (static_cast<uintptr_t>(origRegs.sp) - 0x400ULL) & ~0xFULL;
    size_t len = strlen(soPath) + 1;
    if (WriteRemote(pid, strAddr, soPath, len)) {
        uint64_t dlArgs[2] = {static_cast<uint64_t>(strAddr), RTLD_NOW | RTLD_GLOBAL};
        uint64_t handle = 0;
        if (CallRemote(pid, remoteDlopen, dlArgs, 2, handle) && handle != 0) {
            printf("Injected! dlopen handle=0x%lx\n", static_cast<unsigned long>(handle));
            ok = true;
        } else {
            fprintf(stderr, "Remote dlopen failed (handle=0x%llx)\n",
                    static_cast<unsigned long long>(handle));
        }
    } else {
        fprintf(stderr, "WriteRemote to stack failed\n");
    }

    ClearSyscall(pid);
    SetRegs(pid, origRegs);
    ptrace(PTRACE_DETACH, pid, nullptr, nullptr);
    return ok ? 0 : 7;
}
