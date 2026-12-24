// First program of the OPD2404 storage reader: the tablet's stock Linux kernel, started with "fastboot boot", gives the computer a shell
// over USB. It mounts nothing and marks every disk read-only. Without a computer it restarts into fastboot, never into Android.
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <net/if.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define GADGET  "/config/usb_gadget/g1"
#define SSUSB   "/sys/bus/platform/devices/a600000.ssusb/mode"
#define PORT    2323
#define NO_USB_SECONDS      40
#define CODE_SECONDS        3
#define NO_CLIENT_SECONDS   900
#define IDLE_SECONDS        7200
#define STUCK_SECONDS       40

static FILE *logfile;
static time_t now(void) { struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t); return t.tv_sec; }

static void note(const char *format, ...)
{
    char text[400];
    va_list args;
    va_start(args, format); vsnprintf(text, sizeof(text), format, args); va_end(args);
    if (logfile) { fprintf(logfile, "[%ld] %s\n", (long)now(), text); fflush(logfile); }
    int kmsg = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
    if (kmsg >= 0) { dprintf(kmsg, "<5>pad-reader: %s\n", text); close(kmsg); }
}

static int put(const char *path, const char *value)
{
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    ssize_t n = fd < 0 ? -1 : write(fd, value, strlen(value));
    int error = n < 0 ? errno : 0;
    if (fd >= 0) close(fd);
    if (error) note("write %s: %s", path, strerror(error));
    return error ? -1 : 0;
}

static int get(const char *path, char *out, size_t size)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t n = fd < 0 ? -1 : read(fd, out, size - 1);
    if (fd >= 0) close(fd);
    out[n > 0 ? n : 0] = 0;
    out[strcspn(out, "\n")] = 0;
    return n > 0 ? 0 : -1;
}

// The stock kernel has no devtmpfs. Create the nodes from sysfs, and keep each disk read-only from the moment it appears.
static void makeNodes(const char *kind, mode_t type)
{
    DIR *dir = opendir(kind);
    struct dirent *entry;
    while (dir && (entry = readdir(dir))) {
        unsigned major, minor;
        char path[300], line[256], node[300] = "";
        if (sscanf(entry->d_name, "%u:%u", &major, &minor) != 2) continue;
        snprintf(path, sizeof(path), "%s/%s/uevent", kind, entry->d_name);
        FILE *file = fopen(path, "re");
        while (file && fgets(line, sizeof(line), file))
            if (!strncmp(line, "DEVNAME=", 8)) { line[strcspn(line, "\n")] = 0; snprintf(node, sizeof(node), "/dev/%s", line + 8); }
        if (file) fclose(file);
        if (!node[0] || !access(node, F_OK)) continue;
        for (char *slash = strchr(node + 5, '/'); slash; slash = strchr(slash + 1, '/')) { *slash = 0; mkdir(node, 0755); *slash = '/'; }
        if (type == S_IFBLK) {
            char temporary[320];
            snprintf(temporary, sizeof(temporary), "/dev/.new-%u-%u", major, minor);
            if (mknod(temporary, type | 0600, makedev(major, minor))) continue;
            int fd = open(temporary, O_RDONLY | O_NONBLOCK | O_CLOEXEC), on = 1;
            if (fd < 0 || ioctl(fd, BLKROSET, &on)) {
                if (fd >= 0) close(fd);
                unlink(temporary);
                continue;
            }
            close(fd);
            rename(temporary, node);
        } else {
            mknod(node, type | 0600, makedev(major, minor));
        }
    }
    if (dir) closedir(dir);
}

// The byte that "reboot bootloader" uses (pmk8550 SDAM 0x7100 + 0x48, bits 1 to 7, value 2). Set early, so that a crash also ends in fastboot.
static int setRestartReason(void)
{
    static const char base[] = "/sys/bus/nvmem/devices";
    DIR *dir = opendir(base);
    struct dirent *entry;
    int done = 0;
    while (dir && !done && (entry = readdir(dir))) {
        char path[400], target[600];
        snprintf(path, sizeof(path), "%s/%s/of_node", base, entry->d_name);
        ssize_t n = readlink(path, target, sizeof(target) - 1);
        if (n <= 0) continue;
        target[n] = 0;
        if (!strstr(target, "/sdam@7100") || !strstr(target, "pmk8550@0")) continue;
        snprintf(path, sizeof(path), "%s/%s/nvmem", base, entry->d_name);
        int fd = open(path, O_RDWR | O_CLOEXEC);
        unsigned char value = 0;
        if (fd >= 0 && pread(fd, &value, 1, 0x48) == 1) {
            unsigned char wanted = (value & 1) | (2 << 1);
            done = pwrite(fd, &wanted, 1, 0x48) == 1;
            note("restart reason %02x -> %02x: %s", value, wanted, done ? "ok" : strerror(errno));
        }
        if (fd >= 0) close(fd);
    }
    if (dir) closedir(dir);
    return done;
}

static void restartToFastboot(const char *why)
{
    note("restarting to fastboot: %s", why);
    setRestartReason();
    sync();
    syscall(SYS_reboot, 0xfee1dead, 672274793, 0xA1B2C3D4, "bootloader");
    note("restart: %s", strerror(errno));
}

// A separate process restarts the tablet when the main loop hangs, also when the ordinary restart itself does not finish.
static void guard(const volatile time_t *alive)
{
    for (;;) {
        sleep(2);
        if (now() - *alive <= STUCK_SECONDS) continue;
        note("the main loop is stuck");
        setRestartReason();
        put("/proc/sysrq-trigger", "b");
    }
}

static void loadModules(void)
{
    char name[128], path[200];
    FILE *list = fopen("/reader/modules", "re");
    unsigned ok = 0, bad = 0;
    while (list && fgets(name, sizeof(name), list)) {
        name[strcspn(name, "\n")] = 0;
        snprintf(path, sizeof(path), "/lib/modules/%s", name);
        pid_t child = fork();
        if (child == 0) {
            int fd = open(path, O_RDONLY | O_CLOEXEC);
            _exit(fd < 0 || syscall(SYS_finit_module, fd, "", 0) ? (errno ? errno : 1) : 0);
        }
        int status = 0, waited = 0;
        while (waitpid(child, &status, WNOHANG) == 0) {
            if (++waited > 800) { note("module %s: still loading after 8 s", name); status = -1; break; }
            usleep(10000);
        }
        if (status > 0) note("module %s: %s", name, WIFEXITED(status) ? strerror(WEXITSTATUS(status)) : "killed");
        status ? ++bad : ++ok;
    }
    note("modules: %u loaded, %u not", ok, bad);
    _exit(0);
}

static int makeGadget(void)
{
    mkdir(GADGET, 0755);
    if (access(GADGET, F_OK)) return 0;
    put(GADGET "/idVendor", "0x18d1"); put(GADGET "/idProduct", "0xd00d");
    put(GADGET "/bcdUSB", "0x0200"); put(GADGET "/max_speed", "high-speed");
    mkdir(GADGET "/strings/0x409", 0755);
    put(GADGET "/strings/0x409/manufacturer", "UniXNU"); put(GADGET "/strings/0x409/product", "OPD2404 storage reader");
    put(GADGET "/strings/0x409/serialnumber", "PADREADER");
    mkdir(GADGET "/configs/b.1", 0755); mkdir(GADGET "/configs/b.1/strings/0x409", 0755);
    put(GADGET "/configs/b.1/strings/0x409/configuration", "reader"); put(GADGET "/configs/b.1/MaxPower", "500");
    mkdir(GADGET "/functions/ncm.0", 0755); mkdir(GADGET "/functions/gser.0", 0755);
    put(GADGET "/functions/ncm.0/dev_addr", "02:50:41:44:00:01"); put(GADGET "/functions/ncm.0/host_addr", "02:50:41:44:00:02");
    if (symlink(GADGET "/functions/ncm.0", GADGET "/configs/b.1/f1")) note("ncm: %s", strerror(errno));
    if (symlink(GADGET "/functions/gser.0", GADGET "/configs/b.1/f2")) note("gser: %s", strerror(errno));
    return 1;
}

static int bindGadget(void)
{
    static const char udc[] = "a600000.dwc3";
    if (access("/sys/class/udc/a600000.dwc3", F_OK)) return 0;
    int ok = !put(GADGET "/UDC", udc);
    note("USB controller bound: %d", ok);
    return ok;
}

static int networkUp(void)
{
    char name[IFNAMSIZ];
    struct ifreq request;
    if (get(GADGET "/functions/ncm.0/ifname", name, sizeof(name)) || strchr(name, '%')) return 0;
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0), ok = 1;
    struct sockaddr_in *address = (struct sockaddr_in *)&request.ifr_addr;
    const char *values[] = { "192.168.77.1", "255.255.255.0" };
    const int calls[] = { SIOCSIFADDR, SIOCSIFNETMASK };
    for (int i = 0; i < 2; ++i) {
        memset(&request, 0, sizeof(request)); strcpy(request.ifr_name, name);
        address->sin_family = AF_INET; inet_pton(AF_INET, values[i], &address->sin_addr);
        ok &= !ioctl(fd, calls[i], &request);
    }
    memset(&request, 0, sizeof(request)); strcpy(request.ifr_name, name);
    ok &= !ioctl(fd, SIOCGIFFLAGS, &request);
    request.ifr_flags |= IFF_UP | IFF_RUNNING;
    ok &= !ioctl(fd, SIOCSIFFLAGS, &request);
    note("network %s: %s", name, ok ? "up" : strerror(errno));
    close(fd);
    if (ok) {
        FILE *config = fopen("/reader/udhcpd.conf", "we");
        if (config) {
            fprintf(config, "start 192.168.77.2\nend 192.168.77.2\ninterface %s\nlease_file /reader/leases\npidfile /reader/udhcpd.pid\n"
                    "option subnet 255.255.255.0\noption lease 86400\n", name);
            fclose(config);
        }
        close(open("/reader/leases", O_CREAT | O_WRONLY | O_CLOEXEC, 0600));
        if (fork() == 0) { execl("/busybox", "busybox", "udhcpd", "-f", "/reader/udhcpd.conf", NULL); _exit(127); }
    }
    return ok;
}

static int listenSocket(void)
{
    int fd = socket(AF_INET6, SOCK_STREAM | SOCK_CLOEXEC, 0), on = 1, off = 0;
    struct sockaddr_in6 any = { .sin6_family = AF_INET6, .sin6_port = htons(PORT) };
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof(off));
    if (fd < 0 || bind(fd, (struct sockaddr *)&any, sizeof(any)) || listen(fd, 8)) { note("listen: %s", strerror(errno)); return -1; }
    return fd;
}

// One connection is one command: its first line. The rest of the connection is the command's input, and all output goes back.
static void serve(int fd)
{
    char line[8192];
    size_t used = 0;
    while (used < sizeof(line) - 1 && read(fd, line + used, 1) == 1 && line[used] != '\n') ++used;
    line[used] = 0;
    dup2(fd, 0); dup2(fd, 1); dup2(fd, 2);
    if (!strcmp(line, "fastboot")) { puts("restarting to fastboot"); fflush(stdout); shutdown(1, SHUT_RDWR); sleep(1); kill(1, SIGUSR1); _exit(0); }
    signal(SIGCHLD, SIG_DFL);
    execl("/busybox", "busybox", "sh", "-c", line, NULL);
    _exit(127);
}

static volatile sig_atomic_t wantRestart;
static void onRestart(int signal) { (void)signal; wantRestart = 1; }

// Does the device of this device-tree node have a driver?
static int hasDriver(const char *node)
{
    static const char *const buses[] = { "platform", "i2c", "spmi", "amba" };
    int found = 0;
    for (int bus = 0; bus < 4 && !found; ++bus) {
        char base[64], path[500], target[700];
        snprintf(base, sizeof(base), "/sys/bus/%s/devices", buses[bus]);
        DIR *dir = opendir(base);
        struct dirent *entry;
        while (dir && !found && (entry = readdir(dir))) {
            snprintf(path, sizeof(path), "%s/%s/of_node", base, entry->d_name);
            ssize_t n = readlink(path, target, sizeof(target) - 1);
            if (n <= 0) continue;
            target[n] = 0;
            size_t length = strlen(node);
            if ((size_t)n < length || strcmp(target + n - length, node)) continue;
            snprintf(path, sizeof(path), "%s/%s/driver", base, entry->d_name);
            found = !access(path, F_OK);
        }
        if (dir) closedir(dir);
    }
    return found;
}

// The number of the first node in /reader/watch that has no driver, from the line given in /reader/watch-from. 0: all have one.
static int firstUnbound(void)
{
    char line[300], from[16];
    int number = 0, start = get("/reader/watch-from", from, sizeof(from)) ? 0 : atoi(from);
    FILE *list = fopen("/reader/watch", "re");
    while (list && fgets(line, sizeof(line), list)) {
        line[strcspn(line, "\n")] = 0;
        if (++number > start && !hasDriver(line)) { fclose(list); note("no driver: %s", line); return number - start; }
    }
    if (list) fclose(list);
    return 0;
}

// Without USB the only message to the computer is time: the restart into fastboot waits CODE_SECONDS for each step that worked.
static int usbProgress(int mode, int bound, int loading)
{
    static const char *const states[] = { "not attached", "attached", "powered", "default", "addressed", "configured", "suspended" };
    char state[32];
    int code = 0;
    if (!access(SSUSB, F_OK)) code = 1;
    if (mode) code = 2;
    if (!access("/sys/class/udc/a600000.dwc3", F_OK)) code = 3;
    if (bound) {
        code = 4;
        get("/sys/class/udc/a600000.dwc3/state", state, sizeof(state));
        for (int i = 0; i < 7; ++i) if (!strcmp(state, states[i])) code = 4 + i;
    }
    return code + (loading ? 11 : 0);
}

int main(void)
{
    mkdir("/proc", 0755); mkdir("/sys", 0755); mkdir("/dev", 0755); mkdir("/config", 0755); mkdir("/reader", 0755); mkdir("/bin", 0755); mkdir("/tmp", 0777);
    mount("proc", "/proc", "proc", 0, NULL); mount("sysfs", "/sys", "sysfs", 0, NULL); mount("tmpfs", "/dev", "tmpfs", 0, "mode=0755");
    mknod("/dev/null", S_IFCHR | 0666, makedev(1, 3)); mknod("/dev/zero", S_IFCHR | 0666, makedev(1, 5));
    mknod("/dev/kmsg", S_IFCHR | 0600, makedev(1, 11)); mknod("/dev/urandom", S_IFCHR | 0666, makedev(1, 9));
    int null = open("/dev/null", O_RDWR);
    for (int i = 0; i < 3; ++i) if (null != i) dup2(null, i);
    mount("configfs", "/config", "configfs", 0, NULL);
    logfile = fopen("/reader/log", "ae");
    note("started, pid %d", getpid());
    setenv("PATH", "/bin", 1);
    signal(SIGUSR1, onRestart); signal(SIGPIPE, SIG_IGN);
    if (fork() == 0) { execl("/busybox", "busybox", "--install", "-s", "/bin", NULL); _exit(127); }
    volatile time_t *alive = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    *alive = now();
    if (fork() == 0) guard(alive);
    pid_t loader = fork();
    if (loader == 0) loadModules();
    time_t leaveAt = 0;

    int reason = 0, gadget = 0, mode = 0, bound = 0, network = 0, configured = 0, server = -1;
    time_t start = now(), lastUse = start, lastClient = 0;
    pid_t serial = 0;
    unsigned active = 0;
    pid_t clients[16] = { 0 };
    for (;;) {
        char state[32];
        pid_t gone;
        int status;
        *alive = now();
        while ((gone = waitpid(-1, &status, WNOHANG)) > 0) {
            if (gone == serial) serial = 0;
            if (gone == loader) loader = 0;
            for (int i = 0; i < 16; ++i) if (clients[i] == gone) { clients[i] = 0; --active; lastUse = now(); }
        }
        makeNodes("/sys/dev/char", S_IFCHR); makeNodes("/sys/dev/block", S_IFBLK);
        if (!reason) reason = setRestartReason();
        if (!gadget) gadget = makeGadget();
        if (!mode && !access(SSUSB, W_OK)) { mode = !put(SSUSB, "peripheral"); note("USB role set: %d", mode); }
        if (gadget && !bound) bound = bindGadget();
        if (bound && !network) network = networkUp();
        if (network && server < 0) server = listenSocket();
        if (bound && !serial && !access("/dev/ttyGS0", F_OK) && (serial = fork()) == 0) {
            setsid();
            int tty = open("/dev/ttyGS0", O_RDWR);
            for (int i = 0; i < 3; ++i) dup2(tty, i);
            execl("/busybox", "busybox", "sh", "-i", NULL); _exit(127);
        }
        int is = bound && !get("/sys/class/udc/a600000.dwc3/state", state, sizeof(state)) && !strcmp(state, "configured");
        if (is != configured) { configured = is; note("computer %s", is ? "connected" : "gone"); lastUse = now(); }

        if (wantRestart) { wantRestart = 0; restartToFastboot("asked by the computer"); }
        time_t quiet = now() - lastUse;
        if (configured) leaveAt = 0;
        else if (!leaveAt && quiet >= NO_USB_SECONDS) {
            int code = access("/reader/watch", F_OK) ? usbProgress(mode, bound, loader != 0) : firstUnbound();
            leaveAt = now() + code * CODE_SECONDS;
            note("no computer on USB, step %d", code);
        }
        if (!active && ((leaveAt && now() >= leaveAt) || (!lastClient && quiet > NO_CLIENT_SECONDS) || quiet > IDLE_SECONDS)) {
            restartToFastboot(configured ? "nobody uses it" : "no computer on USB");
            lastUse = now();
            leaveAt = 0;
        }
        struct pollfd wait = { .fd = server, .events = POLLIN };
        if (poll(&wait, 1, 200) > 0 && active < 16) {
            int fd = accept4(server, NULL, NULL, SOCK_CLOEXEC), on = 1;
            if (fd >= 0) {
                setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
                lastUse = lastClient = now();
                pid_t child = fork();
                if (child == 0) serve(fd);
                for (int i = 0; child > 0 && i < 16; ++i) if (!clients[i]) { clients[i] = child; ++active; break; }
                close(fd);
            }
        }
    }
}
