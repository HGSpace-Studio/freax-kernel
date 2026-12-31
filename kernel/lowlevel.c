#include <freax/types.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>
#include <freax/fs.h>
#include <freax/vfs.h>
#include <freax/net.h>
#include <freax/time.h>
#include <freax/mm.h>

typedef void (*fxlow_out)(const char *text, usize len);

static fxlow_out emit_out;

static void outf(const char *fmt, ...)
{
    char buf[512];
    __builtin_va_list ap;
    int n;

    __builtin_va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    __builtin_va_end(ap);
    if (n > 0)
        emit_out(buf, MIN((usize)n, sizeof(buf) - 1));
}

static int parse_ipv4(const char *s, u32 *out)
{
    u32 part[4] = { 0, 0, 0, 0 };
    int idx = 0;
    int digits = 0;

    while (*s) {
        if (*s >= '0' && *s <= '9') {
            if (idx > 3 || digits >= 3)
                return -EINVAL;
            part[idx] = part[idx] * 10 + (u32)(*s - '0');
            if (part[idx] > 255)
                return -EINVAL;
            digits++;
        } else if (*s == '.') {
            if (!digits || idx >= 3)
                return -EINVAL;
            idx++;
            digits = 0;
        } else {
            return -EINVAL;
        }
        s++;
    }
    if (idx != 3 || !digits)
        return -EINVAL;
    *out = IP_ADDR(part[0], part[1], part[2], part[3]);
    return 0;
}

static int ci_ncmp(const char *a, const char *b, usize n)
{
    for (usize i = 0; i < n; i++) {
        char ca = a[i];
        char cb = b[i];

        if (ca >= 'a' && ca <= 'z')
            ca = (char)(ca - 'a' + 'A');
        if (cb >= 'a' && cb <= 'z')
            cb = (char)(cb - 'a' + 'A');
        if (ca != cb)
            return (u8)ca - (u8)cb;
        if (!ca)
            return 0;
    }
    return 0;
}

static int read_all(const char *path, u8 **out, usize *out_len)
{
    usize size = 0;
    u32 type = 0;
    u8 *buf;
    int fd;
    usize done = 0;

    if (fs_stat(path, &size, &type) != 0)
        return -ENOENT;
    if (type != FS_TYPE_FILE)
        return -EISDIR;
    if (size == 0 || size > 4u * 1024 * 1024)
        return -EFBIG;
    buf = kmalloc(size);
    if (!buf)
        return -ENOMEM;
    fd = fs_open(path, FS_O_RDONLY);
    if (fd < 0) {
        kfree(buf);
        return fd;
    }
    while (done < size) {
        int n = fs_read(fd, buf + done, size - done);

        if (n <= 0)
            break;
        done += (usize)n;
    }
    fs_close(fd);
    if (done != size) {
        kfree(buf);
        return -EIO;
    }
    *out = buf;
    *out_len = size;
    return 0;
}

static int check_pattern(const char *path, u32 mul, u32 add, usize expected)
{
    usize size = 0;
    u32 type = 0;
    u8 buf[4096];
    usize off = 0;
    usize start;
    usize elapsed;
    int fd;

    if (fs_stat(path, &size, &type) != 0)
        return -ENOENT;
    if (type != FS_TYPE_FILE || size != expected)
        return -EIO;
    fd = fs_open(path, FS_O_RDONLY);
    if (fd < 0)
        return fd;
    start = (usize)time_uptime_ms();
    while (off < size) {
        usize want = MIN(sizeof(buf), size - off);
        int n = fs_read(fd, buf, want);

        if (n <= 0) {
            fs_close(fd);
            return -EIO;
        }
        for (int i = 0; i < n; i++) {
            u8 expect = (u8)(((off + (usize)i) * mul + add) & 0xFF);

            if (buf[i] != expect) {
                fs_close(fd);
                return -EILSEQ;
            }
        }
        off += (usize)n;
    }
    fs_close(fd);
    elapsed = (usize)time_uptime_ms() - start;
    if (elapsed == 0)
        elapsed = 1;
    outf("check: %s size=%lu ok elapsed=%lums throughput=%luKiB/s\n", path,
         size, elapsed, (size / 1024) * 1000 / elapsed);
    return 0;
}

static int compare_file(const char *path, const char *expect)
{
    usize size = 0;
    u32 type = 0;
    char buf[256];
    int fd;
    int n;

    if (fs_stat(path, &size, &type) != 0 || type != FS_TYPE_FILE)
        return -ENOENT;
    if (size != strlen(expect))
        return -EIO;
    fd = fs_open(path, FS_O_RDONLY);
    if (fd < 0)
        return fd;
    n = fs_read(fd, buf, sizeof(buf));
    fs_close(fd);
    if (n != (int)size || memcmp(buf, expect, size) != 0)
        return -EIO;
    return 0;
}

static void cmd_readstat(const char *arg)
{
    u8 sink[4096];
    usize total = 0;
    int last = 0;
    int fd;

    if (!arg || !*arg) {
        outf("readstat: usage readstat FILE\n");
        return;
    }
    fd = fs_open(arg, FS_O_RDONLY);
    if (fd < 0) {
        outf("readstat: %s open=%d\n", arg, fd);
        return;
    }
    for (u32 i = 0; i < 100000; i++) {
        int n = fs_read(fd, sink, sizeof(sink));

        if (n < 0) {
            last = n;
            break;
        }
        if (n == 0)
            break;
        total += (usize)n;
    }
    fs_close(fd);
    outf("readstat: %s bytes=%lu result=%d\n", arg, total, last);
}

static void cmd_mounts(const char *arg)
{
    (void)arg;
    for (u32 i = 0; i < vfs_mount_count(); i++) {
        const char *path = NULL;

        if (vfs_mount_at(i, &path) == 0)
            outf("mount: %s\n", path && *path ? path : "/");
    }
}

static void cmd_fscheck(const char *arg)
{
    int fails = 0;

    (void)arg;
    if (compare_file("/fat/HELLO.TXT", "hello fat32\n") == 0)
        outf("fscheck: fat 8.3 read ok\n");
    else {
        outf("fscheck: fat 8.3 read FAIL\n");
        fails++;
    }
    if (compare_file("/fat/a very long filename with spaces.txt",
                     "hello fat32\n") == 0)
        outf("fscheck: fat lfn read ok\n");
    else {
        outf("fscheck: fat lfn read FAIL\n");
        fails++;
    }
    if (compare_file("/fat/DIR/SUB/deep.bin", "hello fat32\n") == 0)
        outf("fscheck: fat nested read ok\n");
    else {
        outf("fscheck: fat nested read FAIL\n");
        fails++;
    }
    if (check_pattern("/fat/BIG.BIN", 37, 11, 300 * 1024) == 0)
        outf("fscheck: fat cross-cluster ok\n");
    else {
        outf("fscheck: fat cross-cluster FAIL\n");
        fails++;
    }
    if (check_pattern("/fat/DIR/SUB/BIG2.BIN", 37, 11, 300 * 1024) != 0) {
        outf("fscheck: fat nested big FAIL\n");
        fails++;
    }
    if (compare_file("/iso/hello.txt", "hello iso9660\n") == 0)
        outf("fscheck: iso root read ok\n");
    else {
        outf("fscheck: iso root read FAIL\n");
        fails++;
    }
    if (compare_file("/iso/DOCS/readme.txt", "rock ridge name\n") == 0)
        outf("fscheck: iso rock-ridge read ok\n");
    else {
        outf("fscheck: iso rock-ridge read FAIL\n");
        fails++;
    }
    if (compare_file("/iso/DOCS/NEST/deep file.txt", "nested iso file\n") == 0)
        outf("fscheck: iso multilevel read ok\n");
    else {
        outf("fscheck: iso multilevel read FAIL\n");
        fails++;
    }
    if (check_pattern("/iso/payload.bin", 17, 3, 200 * 1024) == 0)
        outf("fscheck: iso large read ok\n");
    else {
        outf("fscheck: iso large read FAIL\n");
        fails++;
    }
    outf("fscheck: %s failures=%d\n", fails ? "FAIL" : "PASS", fails);
}

static void cmd_fstmp(const char *arg)
{
    char name[64];
    int fd;
    int off;

    (void)arg;
    fd = fs_open("/tmp/fxlow.tmp", FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
    if (fd < 0) {
        outf("tmpfs: create FAIL %d\n", fd);
        return;
    }
    fs_write(fd, (void *)"tmpfs-data", 10);
    fs_close(fd);
    fd = fs_open("/tmp/fxlow.tmp", FS_O_RDONLY);
    if (fd < 0) {
        outf("tmpfs: open FAIL %d\n", fd);
        return;
    }
    off = fs_read(fd, name, sizeof(name));
    fs_close(fd);
    if (off == 10 && memcmp(name, "tmpfs-data", 10) == 0)
        outf("tmpfs: write/read ok bytes=%d\n", off);
    else
        outf("tmpfs: write/read FAIL\n");
    fs_unlink("/tmp/fxlow.tmp");
}

static void cmd_devcheck(const char *arg)
{
    u8 buf[32];
    int fd;
    int n;
    int zeros = 1;
    int distinct = 0;

    (void)arg;
    fd = fs_open("/dev/zero", FS_O_RDONLY);
    n = fd >= 0 ? fs_read(fd, buf, sizeof(buf)) : -1;
    if (fd >= 0)
        fs_close(fd);
    for (int i = 0; i < n; i++)
        if (buf[i])
            zeros = 0;
    outf("dev: zero %s bytes=%d\n", zeros && n == 32 ? "ok" : "FAIL", n);
    fd = fs_open("/dev/null", FS_O_RDONLY);
    n = fd >= 0 ? fs_read(fd, buf, sizeof(buf)) : -1;
    if (fd >= 0)
        fs_close(fd);
    outf("dev: null %s bytes=%d\n", n == 0 ? "ok" : "FAIL", n);
    fd = fs_open("/dev/urandom", FS_O_RDONLY);
    n = fd >= 0 ? fs_read(fd, buf, sizeof(buf)) : -1;
    if (fd >= 0)
        fs_close(fd);
    for (int i = 1; i < n; i++)
        if (buf[i] != buf[0])
            distinct = 1;
    outf("dev: urandom %s bytes=%d\n",
         n == 32 && distinct ? "ok" : "FAIL", n);
}

static void cmd_loopback(const char *arg)
{
    struct netdev *dev = netdev_default();
    struct fx_epoll_event ev[4];
    char buf[64];
    int listen;
    int client;
    int server;
    int ep;
    int pipes[2];
    int n;

    (void)arg;
    if (!dev) {
        outf("loopback: FAIL no netdev\n");
        return;
    }
    udp_unbind(26010);
    udp_unbind(26011);
    if (udp_bind(26011) != 0 || udp_bind(26010) != 0) {
        outf("loopback: udp bind FAIL\n");
        return;
    }
    n = udp_send(dev, IP_ADDR(127, 0, 0, 1), 26010, 26011, "udp-ping", 8);
    if (n == 0 &&
        udp_recv(26011, buf, sizeof(buf), NULL, NULL, 1000) == 8 &&
        memcmp(buf, "udp-ping", 8) == 0)
        outf("loopback: udp ok bytes=8\n");
    else
        outf("loopback: udp FAIL\n");
    udp_unbind(26011);
    udp_unbind(26010);
    listen = tcp_listen(26020);
    if (listen < 0) {
        outf("loopback: tcp listen FAIL %d\n", listen);
        return;
    }
    client = tcp_connect(IP_ADDR(127, 0, 0, 1), 26020);
    server = client >= 0 ? tcp_accept(listen, 1000) : -1;
    if (client >= 0 && server >= 0 &&
        tcp_send(client, "tcp-hello", 9) == 9 &&
        tcp_recv(server, buf, sizeof(buf)) == 9 &&
        memcmp(buf, "tcp-hello", 9) == 0 &&
        tcp_send(server, "tcp-world", 9) == 9 &&
        tcp_recv(client, buf, sizeof(buf)) == 9 &&
        memcmp(buf, "tcp-world", 9) == 0)
        outf("loopback: tcp ok bytes=9\n");
    else
        outf("loopback: tcp FAIL client=%d server=%d\n", client, server);
    if (client >= 0)
        tcp_close(client);
    if (server >= 0)
        tcp_close(server);
    tcp_close(listen);
    ep = fx_epoll_create(0);
    if (ep < 0 || fs_pipe(pipes) != 0) {
        outf("loopback: epoll setup FAIL\n");
        if (ep >= 0)
            fx_epoll_close(ep);
        return;
    }
    fs_write(pipes[1], (void *)"x", 1);
    if (fx_epoll_ctl(ep, 1, pipes[0], FX_EPOLLIN) == 0 &&
        fx_epoll_wait(ep, ev, 4, 100) == 1 && (ev[0].events & FX_EPOLLIN))
        outf("loopback: epoll pipe ok\n");
    else
        outf("loopback: epoll pipe FAIL\n");
    fs_close(pipes[0]);
    fs_close(pipes[1]);
    {
        long s = sys_socket(2);

        if (s >= 0 && sys_bind(s, 26030) == 0) {
            udp_send(dev, IP_ADDR(127, 0, 0, 1), 26031, 26030, "x", 1);
            if (fx_epoll_ctl(ep, 1, s, FX_EPOLLIN) == 0 &&
                fx_epoll_wait(ep, ev, 4, 100) == 1 &&
                (ev[0].events & FX_EPOLLIN))
                outf("loopback: epoll socket ok\n");
            else
                outf("loopback: epoll socket FAIL\n");
        } else {
            outf("loopback: epoll socket setup FAIL\n");
        }
        if (s >= 0)
            sys_socket_close(s);
    }
    fx_epoll_close(ep);
}

static void cmd_dhcp(const char *arg)
{
    struct net_dhcp_lease lease;
    usize start = (usize)time_uptime_ms();
    int ret;

    (void)arg;
    ret = net_dhcp_run(&lease, 4000);
    if (ret == 0)
        outf("dhcp: ok ip=%u.%u.%u.%u mask=%u.%u.%u.%u gw=%u.%u.%u.%u "
             "dns=%u.%u.%u.%u lease=%us elapsed=%lums\n",
             (lease.ip >> 24) & 0xFF, (lease.ip >> 16) & 0xFF,
             (lease.ip >> 8) & 0xFF, lease.ip & 0xFF,
             (lease.mask >> 24) & 0xFF, (lease.mask >> 16) & 0xFF,
             (lease.mask >> 8) & 0xFF, lease.mask & 0xFF,
             (lease.gateway >> 24) & 0xFF, (lease.gateway >> 16) & 0xFF,
             (lease.gateway >> 8) & 0xFF, lease.gateway & 0xFF,
             (lease.dns >> 24) & 0xFF, (lease.dns >> 16) & 0xFF,
             (lease.dns >> 8) & 0xFF, lease.dns & 0xFF,
             lease.lease_secs, (usize)time_uptime_ms() - start);
    else
        outf("dhcp: fail err=%d elapsed=%lums\n", ret,
             (usize)time_uptime_ms() - start);
}

static void cmd_dns(const char *arg)
{
    char name[256];
    char server[64] = "";
    const char *sp;
    u32 ip = 0;
    u32 srv;
    u16 port = 0;
    usize start;
    int ret;

    if (!arg || !*arg) {
        outf("dns: usage dns NAME [SERVER[:PORT]]\n");
        return;
    }
    sp = strchr(arg, ' ');
    if (sp) {
        usize n = (usize)(sp - arg);

        if (n >= sizeof(name))
            n = sizeof(name) - 1;
        memcpy(name, arg, n);
        name[n] = 0;
        strlcpy(server, sp + 1, sizeof(server));
    } else {
        strlcpy(name, arg, sizeof(name));
    }
    srv = net_dns_server();
    if (server[0]) {
        char *colon = strchr(server, ':');
        u32 parsed = 0;

        if (colon) {
            *colon = 0;
            port = (u16)atoi(colon + 1);
        }
        if (parse_ipv4(server, &parsed) == 0)
            srv = parsed;
    }
    start = (usize)time_uptime_ms();
    ret = net_dns_resolve(name, srv, port, 3000, &ip);
    if (ret == 0)
        outf("dns: ok name=%s ip=%u.%u.%u.%u elapsed=%lums\n", name,
             (ip >> 24) & 0xFF, (ip >> 16) & 0xFF, (ip >> 8) & 0xFF, ip & 0xFF,
             (usize)time_uptime_ms() - start);
    else
        outf("dns: fail name=%s err=%d elapsed=%lums\n", name, ret,
             (usize)time_uptime_ms() - start);
}

static void cmd_http(const char *arg)
{
    char url[256];
    char host[128];
    char path[128] = "/";
    char *p;
    char *slash;
    char *colon;
    u16 port = 80;
    static char body[8192];
    usize body_len = 0;
    int status = 0;
    usize start;
    int ret;

    if (!arg || !*arg) {
        outf("http: usage http URL\n");
        return;
    }
    strlcpy(url, arg, sizeof(url));
    p = url;
    if (ci_ncmp(p, "http://", 7) == 0)
        p += 7;
    slash = strchr(p, '/');
    if (slash) {
        strlcpy(path, slash, sizeof(path));
        *slash = 0;
    }
    colon = strchr(p, ':');
    if (colon) {
        *colon = 0;
        port = (u16)atoi(colon + 1);
    }
    strlcpy(host, p, sizeof(host));
    start = (usize)time_uptime_ms();
    ret = net_http_get(host, port, path, body, sizeof(body), &body_len,
                       NULL, &status, 6000);
    if (ret == 0)
        outf("http: ok status=%d bytes=%lu host=%s path=%s elapsed=%lums\n",
             status, body_len, host, path,
             (usize)time_uptime_ms() - start);
    else
        outf("http: fail host=%s path=%s err=%d elapsed=%lums\n", host, path,
             ret, (usize)time_uptime_ms() - start);
    if (body_len) {
        char sample[65];
        usize n = MIN(body_len, sizeof(sample) - 1);
        usize hdr = 0;

        usize resp_len = MIN(strlen(body), 4096);

        for (usize i = 0; i + 3 < resp_len; i++) {
            if (body[i] == '\r' && body[i + 1] == '\n' &&
                body[i + 2] == '\r' && body[i + 3] == '\n') {
                hdr = i + 4;
                break;
            }
        }
        if (hdr < body_len)
            n = MIN(body_len - hdr, sizeof(sample) - 1);
        memcpy(sample, body + hdr, n);
        sample[n] = 0;
        for (usize i = 0; i < n; i++)
            if (sample[i] < 32 || sample[i] > 126)
                sample[i] = '.';
        outf("http: body %s\n", sample);
    }
}

struct gz_bits {
    const u8 *buf;
    usize len;
    usize pos;
    u32 bits;
    int count;
};

static int gz_get(struct gz_bits *b, int n)
{
    u32 v;

    while (b->count < n) {
        if (b->pos >= b->len)
            return -1;
        b->bits |= (u32)b->buf[b->pos++] << b->count;
        b->count += 8;
    }
    v = b->bits & ((1u << n) - 1u);
    b->bits >>= n;
    b->count -= n;
    return (int)v;
}

static void gz_align(struct gz_bits *b)
{
    b->bits = 0;
    b->count = 0;
}

struct gz_huff {
    u16 count[16];
    u16 sym[320];
};

static int gz_build(struct gz_huff *h, const u8 *lens, int n)
{
    int offs[16];
    int total = 0;

    memset(h, 0, sizeof(*h));
    for (int i = 0; i < n; i++)
        h->count[lens[i]]++;
    if (h->count[0] == n)
        return 0;
    for (int len = 1; len < 16; len++)
        total += h->count[len];
    if (!total)
        return -1;
    offs[1] = 0;
    for (int len = 1; len < 15; len++)
        offs[len + 1] = offs[len] + h->count[len];
    for (int i = 0; i < n; i++)
        if (lens[i])
            h->sym[offs[lens[i]]++] = (u16)i;
    return 1;
}

static int gz_decode(struct gz_bits *b, const struct gz_huff *h)
{
    int code = 0;
    int first = 0;
    int index = 0;

    for (int len = 1; len < 16; len++) {
        int bit = gz_get(b, 1);

        if (bit < 0)
            return -1;
        code |= bit;
        {
            int count = h->count[len];

            if (code - first < count)
                return h->sym[index + (code - first)];
            index += count;
            first += count;
            first <<= 1;
            code <<= 1;
        }
    }
    return -1;
}

static int gz_inflate(const u8 *in, usize in_len, u8 *out, usize cap,
                      usize *out_len, usize *used, u32 *n_stored,
                      u32 *n_fixed, u32 *n_dynamic)
{
    struct gz_bits b;
    usize o = 0;
    int final = 0;

    *n_stored = 0;
    *n_fixed = 0;
    *n_dynamic = 0;
    memset(&b, 0, sizeof(b));
    b.buf = in;
    b.len = in_len;
    while (!final) {
        int type;

        final = gz_get(&b, 1);
        type = gz_get(&b, 2);
        if (final < 0 || type < 0)
            return -EIO;
        if (type == 0) {
            int len;
            int nlen;

            (*n_stored)++;
            gz_align(&b);
            len = gz_get(&b, 16);
            nlen = gz_get(&b, 16);
            if (len < 0 || nlen < 0 || (len ^ 0xFFFF) != nlen)
                return -EIO;
            while (len-- > 0) {
                int c = gz_get(&b, 8);

                if (c < 0 || o >= cap)
                    return -EIO;
                out[o++] = (u8)c;
            }
        } else {
            static const u16 lbase[29] = {
                3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
            };
            static const u8 lextra[29] = {
                0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
            };
            static const u16 dbase[30] = {
                1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129,
                193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
                6145, 8193, 12289, 16385, 24577
            };
            static const u8 dextra[30] = {
                0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
                7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
            };
            struct gz_huff lit;
            struct gz_huff dist;
            u8 lens[320];
            int hlit;
            int hdist;
            int hclen;

            memset(&lit, 0, sizeof(lit));
            memset(&dist, 0, sizeof(dist));
            memset(lens, 0, sizeof(lens));
            if (type == 1) {
                int i = 0;

                (*n_fixed)++;
                for (; i < 144; i++)
                    lens[i] = 8;
                for (; i < 256; i++)
                    lens[i] = 9;
                for (; i < 280; i++)
                    lens[i] = 7;
                for (; i < 288; i++)
                    lens[i] = 8;
                if (gz_build(&lit, lens, 288) < 0)
                    return -EIO;
                memset(lens, 5, 32);
                if (gz_build(&dist, lens, 32) < 0)
                    return -EIO;
            } else {
                static const u8 order[19] = {
                    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2,
                    14, 1, 15
                };
                struct gz_huff clen;
                u8 clens[19];
                int total;

                (*n_dynamic)++;
                hlit = gz_get(&b, 5);
                hdist = gz_get(&b, 5);
                hclen = gz_get(&b, 4);
                if (hlit < 0 || hdist < 0 || hclen < 0)
                    return -EIO;
                hlit += 257;
                hdist += 1;
                hclen += 4;
                if (hlit > 286 || hdist > 30)
                    return -EIO;
                memset(clens, 0, sizeof(clens));
                for (int i = 0; i < hclen; i++) {
                    int v = gz_get(&b, 3);

                    if (v < 0)
                        return -EIO;
                    clens[order[i]] = (u8)v;
                }
                if (gz_build(&clen, clens, 19) < 0)
                    return -EIO;
                total = hlit + hdist;
                for (int i = 0; i < total;) {
                    int sym = gz_decode(&b, &clen);
                    int rep;
                    u8 val;

                    if (sym < 0)
                        return -EIO;
                    if (sym < 16) {
                        lens[i++] = (u8)sym;
                        continue;
                    }
                    if (sym == 16) {
                        int v = gz_get(&b, 2);

                        if (v < 0 || i == 0)
                            return -EIO;
                        val = lens[i - 1];
                        rep = 3 + v;
                    } else if (sym == 17) {
                        int v = gz_get(&b, 3);

                        if (v < 0)
                            return -EIO;
                        val = 0;
                        rep = 3 + v;
                    } else {
                        int v = gz_get(&b, 7);

                        if (v < 0)
                            return -EIO;
                        val = 0;
                        rep = 11 + v;
                    }
                    if (i + rep > total)
                        return -EIO;
                    while (rep--)
                        lens[i++] = val;
                }
                if (gz_build(&lit, lens, hlit) < 0)
                    return -EIO;
                if (gz_build(&dist, lens + hlit, hdist) < 0)
                    return -EIO;
            }
            for (u32 guard = 0; guard < 4u * 1024 * 1024; guard++) {
                int sym = gz_decode(&b, &lit);

                if (sym < 0)
                    return -EIO;
                if (sym < 256) {
                    if (o >= cap)
                        return -EIO;
                    out[o++] = (u8)sym;
                    continue;
                }
                if (sym == 256)
                    break;
                sym -= 257;
                if (sym >= 29)
                    return -EIO;
                {
                    int len = lbase[sym];
                    int dsym;
                    int distance;

                    if (lextra[sym]) {
                        int v = gz_get(&b, lextra[sym]);

                        if (v < 0)
                            return -EIO;
                        len += v;
                    }
                    dsym = gz_decode(&b, &dist);
                    if (dsym < 0 || dsym >= 30)
                        return -EIO;
                    distance = dbase[dsym];
                    if (dextra[dsym]) {
                        int v = gz_get(&b, dextra[dsym]);

                        if (v < 0)
                            return -EIO;
                        distance += v;
                    }
                    if (distance > (int)o || o + (usize)len > cap)
                        return -EIO;
                    for (int i = 0; i < len; i++) {
                        out[o] = out[o - (usize)distance];
                        o++;
                    }
                }
            }
        }
    }
    gz_align(&b);
    *out_len = o;
    *used = b.pos;
    return 0;
}

static u32 crc32_bytes(const u8 *p, usize n)
{
    u32 crc = 0xFFFFFFFFu;

    for (usize i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (u32)(-(s32)(crc & 1)));
    }
    return ~crc;
}

static void cmd_fmt_gzip(const char *path)
{
    u8 *in;
    usize in_len;
    u8 *out;
    usize out_len = 0;
    usize used = 0;
    usize off = 10;
    u8 flags;
    char name[64] = "";
    u32 crc;
    u32 isize;
    u32 n_stored = 0;
    u32 n_fixed = 0;
    u32 n_dynamic = 0;
    int ret;

    ret = read_all(path, &in, &in_len);
    if (ret != 0) {
        outf("gzip: open %s FAIL %d\n", path, ret);
        return;
    }
    if (in_len < 18 || in[0] != 0x1F || in[1] != 0x8B || in[2] != 8) {
        outf("gzip: header FAIL\n");
        kfree(in);
        return;
    }
    flags = in[3];
    if (flags & 0x04) {
        u32 xlen;

        if (off + 2 > in_len) {
            outf("gzip: header FAIL\n");
            kfree(in);
            return;
        }
        xlen = (u32)(in[off] | (in[off + 1] << 8));
        off += 2 + xlen;
    }
    if (flags & 0x08) {
        usize n = 0;

        while (off < in_len && in[off] && n + 1 < sizeof(name))
            name[n++] = (char)in[off++];
        name[n] = 0;
        off++;
    }
    if (flags & 0x10) {
        while (off < in_len && in[off])
            off++;
        off++;
    }
    if (flags & 0x02)
        off += 2;
    if (off >= in_len) {
        outf("gzip: header FAIL\n");
        kfree(in);
        return;
    }
    out = kmalloc(1024u * 1024);
    if (!out) {
        kfree(in);
        outf("gzip: nomem\n");
        return;
    }
    ret = gz_inflate(in + off, in_len - off, out, 1024u * 1024, &out_len,
                     &used, &n_stored, &n_fixed, &n_dynamic);
    if (ret != 0) {
        outf("gzip: inflate FAIL %d\n", ret);
        kfree(out);
        kfree(in);
        return;
    }
    off += used;
    if (off + 8 > in_len) {
        outf("gzip: trailer FAIL\n");
        kfree(out);
        kfree(in);
        return;
    }
    crc = (u32)in[off] | ((u32)in[off + 1] << 8) | ((u32)in[off + 2] << 16) |
          ((u32)in[off + 3] << 24);
    isize = (u32)in[off + 4] | ((u32)in[off + 5] << 8) |
            ((u32)in[off + 6] << 16) | ((u32)in[off + 7] << 24);
    if (crc32_bytes(out, out_len) != crc || (u32)out_len != isize) {
        outf("gzip: crc FAIL\n");
        kfree(out);
        kfree(in);
        return;
    }
    outf("gzip: ok name=%s size=%lu crc=%08x blocks=s%u f%u d%u\n",
         name[0] ? name : "-", out_len, crc, n_stored, n_fixed, n_dynamic);
    if (out_len) {
        char sample[65];
        usize n = MIN(out_len, sizeof(sample) - 1);

        memcpy(sample, out, n);
        sample[n] = 0;
        for (usize i = 0; i < n; i++)
            if (sample[i] < 32 || sample[i] > 126)
                sample[i] = '.';
        outf("gzip: body %s\n", sample);
    }
    kfree(out);
    kfree(in);
}

static void cmd_fmt_ar(const char *path)
{
    u8 *in;
    usize in_len;
    usize off = 8;
    u32 count = 0;

    if (read_all(path, &in, &in_len) != 0) {
        outf("ar: open %s FAIL\n", path);
        return;
    }
    if (in_len < 8 || memcmp(in, "!<arch>\n", 8) != 0) {
        outf("ar: magic FAIL\n");
        kfree(in);
        return;
    }
    while (off + 60 <= in_len) {
        char name[17];
        char size[11];
        u32 n;

        memcpy(name, in + off, 16);
        name[16] = 0;
        memcpy(size, in + off + 48, 10);
        size[10] = 0;
        if (in[off + 58] != '`' || in[off + 59] != '\n')
            break;
        n = (u32)atoi(size);
        for (int i = 15; i >= 0 && name[i] == ' '; i--)
            name[i] = 0;
        if (name[0] && name[0] != '/' && off + 60 + n <= in_len) {
            outf("ar: member %s size=%u\n", name, n);
            count++;
        }
        off += 60 + n;
        if (off & 1)
            off++;
    }
    outf("ar: ok members=%u\n", count);
    kfree(in);
}

static u32 be32(const u8 *p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

static void cmd_fmt_bmp(const char *path)
{
    u8 *in;
    usize in_len;
    s32 width;
    s32 height;

    if (read_all(path, &in, &in_len) != 0) {
        outf("bmp: open %s FAIL\n", path);
        return;
    }
    if (in_len < 54 || in[0] != 'B' || in[1] != 'M') {
        outf("bmp: magic FAIL\n");
        kfree(in);
        return;
    }
    width = (s32)((u32)in[18] | ((u32)in[19] << 8) | ((u32)in[20] << 16) |
                  ((u32)in[21] << 24));
    height = (s32)((u32)in[22] | ((u32)in[23] << 8) | ((u32)in[24] << 16) |
                   ((u32)in[25] << 24));
    outf("bmp: ok width=%d height=%d bpp=%u compression=%u size=%lu\n",
         width, height, in[28] | (in[29] << 8), in[30] | (in[31] << 8),
         in_len);
    kfree(in);
}

static void cmd_fmt_png(const char *path)
{
    static const u8 sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    u8 *in;
    usize in_len;
    u32 width;
    u32 height;
    u8 depth;
    u8 ctype;

    if (read_all(path, &in, &in_len) != 0) {
        outf("png: open %s FAIL\n", path);
        return;
    }
    if (in_len < 33 || memcmp(in, sig, 8) != 0 ||
        memcmp(in + 12, "IHDR", 4) != 0) {
        outf("png: signature FAIL\n");
        kfree(in);
        return;
    }
    width = be32(in + 16);
    height = be32(in + 20);
    depth = in[24];
    ctype = in[25];
    if (width == 0 || height == 0) {
        outf("png: ihdr FAIL\n");
        kfree(in);
        return;
    }
    outf("png: ok width=%u height=%u depth=%u color=%u size=%lu\n", width,
         height, depth, ctype, in_len);
    kfree(in);
}

static void cmd_fmt(const char *arg)
{
    char kind[16];
    const char *path;
    const char *space;

    if (!arg || !*arg) {
        outf("fmt: usage fmt ar|gzip|bmp|png FILE\n");
        return;
    }
    space = strchr(arg, ' ');
    if (!space) {
        outf("fmt: missing file\n");
        return;
    }
    {
        usize n = (usize)(space - arg);

        if (n >= sizeof(kind))
            n = sizeof(kind) - 1;
        memcpy(kind, arg, n);
        kind[n] = 0;
        path = space + 1;
        while (*path == ' ')
            path++;
    }
    if (!strcmp(kind, "ar"))
        cmd_fmt_ar(path);
    else if (!strcmp(kind, "gzip") || !strcmp(kind, "gz"))
        cmd_fmt_gzip(path);
    else if (!strcmp(kind, "bmp"))
        cmd_fmt_bmp(path);
    else if (!strcmp(kind, "png"))
        cmd_fmt_png(path);
    else
        outf("fmt: unknown %s\n", kind);
}

void fxlow_shell_help(fxlow_out out)
{
    emit_out = out;
    outf("mounts            list VFS mounts\n");
    outf("readstat FILE     read a file and report size/error\n");
    outf("fscheck           verify FAT32 and ISO9660 fixtures\n");
    outf("fstmp             tmpfs write/read test\n");
    outf("devcheck          /dev synthetic node test\n");
    outf("loopback          UDP/TCP loopback and epoll test\n");
    outf("dhcp              run DHCP client\n");
    outf("dns NAME [IP[:P]] resolve a name\n");
    outf("http URL          HTTP/1.0 GET\n");
    outf("fmt ar|gzip|bmp|png FILE\n");
}

int fxlow_shell_command(const char *cmd, const char *arg, fxlow_out out)
{
    emit_out = out;
    if (!cmd)
        return 0;
    if (!strcmp(cmd, "mounts"))
        cmd_mounts(arg);
    else if (!strcmp(cmd, "readstat"))
        cmd_readstat(arg);
    else if (!strcmp(cmd, "fscheck"))
        cmd_fscheck(arg);
    else if (!strcmp(cmd, "fstmp"))
        cmd_fstmp(arg);
    else if (!strcmp(cmd, "devcheck"))
        cmd_devcheck(arg);
    else if (!strcmp(cmd, "loopback"))
        cmd_loopback(arg);
    else if (!strcmp(cmd, "dhcp"))
        cmd_dhcp(arg);
    else if (!strcmp(cmd, "dns"))
        cmd_dns(arg);
    else if (!strcmp(cmd, "http"))
        cmd_http(arg);
    else if (!strcmp(cmd, "fmt"))
        cmd_fmt(arg);
    else
        return 0;
    return 1;
}