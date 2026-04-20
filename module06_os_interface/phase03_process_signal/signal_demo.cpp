#include <cstdio>
#include <unistd.h>
#include <sys/wait.h>
#include <signal.h>
#include <cstring>
#include <cstdlib>

// ============================================================
// Phase 03: fork/exec/wait + 信号处理
// ============================================================

// SIGSEGV handler: 捕获段错误并打印地址
static void segfault_handler(int sig, siginfo_t* info, void* /*ctx*/) {
    char buf[256];
    int n = snprintf(buf, sizeof(buf),
        "SIGSEGV caught! Fault address: %p  (signal %d)\n",
        info->si_addr, sig);
    write(2, buf, n);
    // 注意：signal handler 中只能用 async-signal-safe 函数
    // printf 不是 async-signal-safe！要用 write()
    _exit(1);
}

int main() {
    // ---- fork/exec/wait demo ----
    printf("Parent PID: %d\n", getpid());

    pid_t pid = fork();
    if (pid < 0) {
        perror("fork"); return 1;
    }

    if (pid == 0) {
        // Child process
        printf("Child PID: %d, Parent: %d\n", getpid(), getppid());
        // exec: replace this process image with 'ls'
        execlp("ls", "ls", "-la", "/tmp", nullptr);
        perror("exec");  // only reached if exec fails
        _exit(1);
    }

    // Parent: wait for child
    int status;
    pid_t waited = waitpid(pid, &status, 0);
    printf("Parent: child %d exited with status %d\n",
           waited, WEXITSTATUS(status));

    // ---- Signal demo ----
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = segfault_handler;
    sa.sa_flags     = SA_SIGINFO;  // use sa_sigaction instead of sa_handler
    sigaction(SIGSEGV, &sa, nullptr);

    printf("\nSIGSEGV handler installed.\n");
    printf("Triggering SIGSEGV by dereferencing null...\n");
    fflush(stdout);

    // Intentionally trigger SIGSEGV
    volatile int* null_ptr = nullptr;
    int x = *null_ptr;  // SIGSEGV! Handler will catch it
    (void)x;

    return 0;
}
