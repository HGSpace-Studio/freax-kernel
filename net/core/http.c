#include <freax/net.h>
#include <freax/string.h>
#include <freax/errno.h>
#include <freax/time.h>
#include <freax/printk.h>

static int http_status(const char *buf, usize len)
{
    if (len < 12 || strncmp(buf, "HTTP/", 5) != 0)
        return -EPROTO;
    {
        const char *p = strchr(buf, ' ');

        if (!p || p + 3 >= buf + len)
            return -EPROTO;
        if (p[1] < '1' || p[1] > '5')
            return -EPROTO;
        return (p[1] - '0') * 100 + (p[2] - '0') * 10 + (p[3] - '0');
    }
}

static const char *http_body(const char *buf, usize len, usize *body_len,
                             usize *header_len, int *content_length)
{
    usize i;

    *content_length = -1;
    *header_len = 0;
    for (i = 0; i + 3 < len; i++) {
        if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' &&
            buf[i + 3] == '\n') {
            usize h = i + 4;
            usize j = 0;

            *header_len = h;

            while (j + 15 < i) {
                if ((buf[j] == 'C' || buf[j] == 'c') &&
                    strncmp(buf + j, "Content-Length:", 15) == 0) {
                    usize k = j + 15;

                    while (k < i && buf[k] == ' ')
                        k++;
                    {
                        int v = 0;

                        while (k < i && buf[k] >= '0' && buf[k] <= '9') {
                            v = v * 10 + (buf[k] - '0');
                            k++;
                        }
                        *content_length = v;
                    }
                    break;
                }
                j++;
            }
            *body_len = len - h;
            if (*content_length >= 0 &&
                (usize)*content_length < *body_len)
                *body_len = (usize)*content_length;
            return buf + h;
        }
    }
    *body_len = 0;
    return NULL;
}

int net_http_get(const char *host, u16 port, const char *path, char *out,
                 usize cap, usize *out_len, usize *header_len, int *status,
                 u64 timeout_ms)
{
    struct netdev *dev = netdev_default();
    u32 ip;
    int conn;
    char req[512];
    usize req_len;
    usize total = 0;
    u64 deadline;
    char cur_host[128];
    char cur_path[256];
    int hops = 0;

    if (!dev)
        return -ENODEV;
    if (!host || !path || !out || cap == 0)
        return -EINVAL;
    snprintf(cur_host, sizeof(cur_host), "%s", host);
    snprintf(cur_path, sizeof(cur_path), "%s", path);
    host = cur_host;
    path = cur_path;
redirect:
    total = 0;
    ip = IP_ADDR(0, 0, 0, 0);
    {
        const char *p = host;
        u32 a = 0, b = 0, c = 0, d = 0;
        int digits = 0;

        while (*p >= '0' && *p <= '9') {
            a = a * 10 + (u32)(*p++ - '0');
            digits++;
        }
        if (*p == '.') {
            p++;
            while (*p >= '0' && *p <= '9') {
                b = b * 10 + (u32)(*p++ - '0');
                digits++;
            }
            if (*p == '.') {
                p++;
                while (*p >= '0' && *p <= '9') {
                    c = c * 10 + (u32)(*p++ - '0');
                    digits++;
                }
                if (*p == '.') {
                    p++;
                    while (*p >= '0' && *p <= '9') {
                        d = d * 10 + (u32)(*p++ - '0');
                        digits++;
                    }
                    if (!*p && digits >= 4)
                        ip = IP_ADDR(a, b, c, d);
                }
            }
        }
    }
    if (!ip) {
        u32 resolved;

        if (net_dns_resolve(host, 0, 0, timeout_ms, &resolved) != 0)
            return -EHOSTUNREACH;
        ip = resolved;
    }
    if (!port)
        port = 80;
    conn = tcp_connect(ip, port);
    if (conn < 0)
        return conn;
    req_len = (usize)snprintf(req, sizeof(req),
                              "GET %s HTTP/1.0\r\nHost: %s\r\n"
                              "User-Agent: Freax-fxlow\r\nConnection: close\r\n\r\n",
                              path, host);
    if (tcp_send(conn, req, req_len) != (int)req_len) {
        tcp_close(conn);
        return -EIO;
    }
    deadline = time_uptime_ms() + timeout_ms;
    while (total + 1 < cap && time_uptime_ms() < deadline) {
        int n = tcp_recv(conn, out + total, cap - total - 1);

        if (n < 0) {
            tcp_close(conn);
            return total ? (int)total : n;
        }
        if (n == 0)
            break;
        total += (usize)n;
    }
    tcp_close(conn);
    out[total] = 0;
    *out_len = total;
    {
        int st = http_status(out, total);

        if (status)
            *status = st;
        if (st < 0)
            return st;
        {
            usize body_len;
            usize header_len_val = 0;
            int cl;

            http_body(out, total, &body_len, &header_len_val, &cl);
            if (cl >= 0 && header_len_val <= total &&
                total - header_len_val < (usize)cl)
                return -ETIMEDOUT;
            *out_len = body_len;
            if (header_len)
                *header_len = header_len_val;
        }
        if (st >= 300 && st < 400 && hops < 4) {
            char loc[256];
            char *lp = strstr(out, "\r\nLocation: ");

            if (!lp)
                lp = strstr(out, "\r\nlocation: ");
            if (lp) {
                int n = 0;

                lp += 12;
                while (*lp && *lp != '\r' && *lp != '\n' && n < 255)
                    loc[n++] = *lp++;
                loc[n] = 0;
            }
            if (lp) {
                pr_info("http: redirect %d -> %s\n", st, loc);
                hops++;
                if (strncmp(loc, "http://", 7) == 0) {
                    char *lhost = loc + 7;
                    char *slash = strchr(lhost, '/');
                    char *colon = strchr(lhost, ':');

                    if (slash)
                        *slash = 0;
                    if (colon && (!slash || colon < slash)) {
                        *colon = 0;
                        port = (u16)atoi(colon + 1);
                    }
                    snprintf(cur_host, sizeof(cur_host), "%s", lhost);
                    snprintf(cur_path, sizeof(cur_path), "%s",
                             slash ? slash + 1 : "");
                    if (cur_path[0] != '/')
                        memmove(cur_path + 1, cur_path,
                                strlen(cur_path) + 1), cur_path[0] = '/';
                } else if (loc[0] == '/') {
                    snprintf(cur_path, sizeof(cur_path), "%s", loc);
                } else {
                    return 0;
                }
                goto redirect;
            }
        }
        return 0;
    }
}