#include <freax/wifi.h>
#include <freax/string.h>
#include <freax/printk.h>
#include <freax/errno.h>
#include <freax/spinlock.h>
#include <freax/net.h>
#include <freax/netdev.h>

struct wifi_ap {
    char ssid[WIFI_SSID_MAX + 1];
    s8 rssi;
    u8 security;
};

enum wifi_state {
    WIFI_STATE_DISCONNECTED = 0,
    WIFI_STATE_CONNECTING,
    WIFI_STATE_CONNECTED
};

static struct spinlock wifi_lock = SPINLOCK_INITIALIZER("wifi-core");
static const struct wifi_radio_ops *wifi_ops;
static char wifi_radio_name[64];
static bool wifi_present;
static int wifi_state;
static bool wifi_scanning;
static struct wifi_ap wifi_aps[WIFI_MAX_APS];
static u32 wifi_ap_count;
static char wifi_ssid[WIFI_SSID_MAX + 1];
static u8 wifi_security;
static char wifi_error[96];
static u32 wifi_scan_serial;
static char wifi_fwtest_name[128];
static int wifi_fwtest_rc = -9999;
static usize wifi_fwtest_bytes;
static struct netdev wifi_netdev;
static bool wifi_netdev_up;
static u64 wifi_net_tx_count;
static u64 wifi_net_rx_count;
static int wifi_net_send(struct netdev *dev, const void *frame, usize len);
static void wifi_net_input_ops(struct netdev *dev, const void *frame,
                               usize len);
static const struct netdev_ops wifi_net_ops = {
    .send = wifi_net_send,
    .rx = wifi_net_input_ops,
};

static int wifi_net_send(struct netdev *dev, const void *frame, usize len)
{
    const struct wifi_radio_ops *ops;
    u64 flags;
    int rc;

    (void)dev;
    flags = spin_lock_irqsave(&wifi_lock);
    ops = wifi_present ? wifi_ops : NULL;
    spin_unlock_irqrestore(&wifi_lock, flags);
    if (!ops || !ops->tx_net)
        return -ENODEV;
    rc = ops->tx_net(frame, len);
    if (rc == 0) {
        flags = spin_lock_irqsave(&wifi_lock);
        wifi_net_tx_count++;
        dev->tx_packets++;
        spin_unlock_irqrestore(&wifi_lock, flags);
    }
    return rc;
}

static void wifi_net_input_ops(struct netdev *dev, const void *frame,
                               usize len)
{
    u64 flags = spin_lock_irqsave(&wifi_lock);

    wifi_net_rx_count++;
    spin_unlock_irqrestore(&wifi_lock, flags);
    eth_input(dev, frame, len);
}

void wifi_net_rx(const void *frame, usize len)
{
    struct netdev *dev = &wifi_netdev;
    u64 flags = spin_lock_irqsave(&wifi_lock);
    bool up = wifi_netdev_up;

    if (up)
        wifi_net_rx_count++;
    spin_unlock_irqrestore(&wifi_lock, flags);
    if (!up || !frame || len < NET_ETH_HLEN)
        return;
    eth_input(dev, frame, len);
}

static void wifi_net_up(void)
{
    const struct wifi_radio_ops *ops;
    u64 flags = spin_lock_irqsave(&wifi_lock);
    u8 mac[6] = { 0x02, 0x46, 0x52, 0x45, 0x41, 0x58 };

    ops = wifi_present ? wifi_ops : NULL;
    spin_unlock_irqrestore(&wifi_lock, flags);
    if (!ops || !ops->tx_net || wifi_netdev_up)
        return;
    if (ops->get_mac)
        (void)ops->get_mac(mac);
    memset(&wifi_netdev, 0, sizeof(wifi_netdev));
    strlcpy(wifi_netdev.name, "wlan0", sizeof(wifi_netdev.name));
    memcpy(wifi_netdev.mac, mac, 6);
    wifi_netdev.mtu = NETDEV_MTU;
    wifi_netdev.ops = &wifi_net_ops;
    if (netdev_register(&wifi_netdev) == 0) {
        flags = spin_lock_irqsave(&wifi_lock);
        wifi_netdev_up = true;
        wifi_net_tx_count = 0;
        wifi_net_rx_count = 0;
        spin_unlock_irqrestore(&wifi_lock, flags);
        if (ops->bridge_eth) {
            struct netdev *eth = netdev_by_name("eth0");

            if (eth)
                netdev_rx_redirect(eth, &wifi_netdev);
        }
        pr_info("wifi: wlan0 up mac=%02x:%02x:%02x:%02x:%02x:%02x\n",
                mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    }
}

static void wifi_net_down(void)
{
    bool was_up;
    u64 flags = spin_lock_irqsave(&wifi_lock);

    was_up = wifi_netdev_up;
    wifi_netdev_up = false;
    spin_unlock_irqrestore(&wifi_lock, flags);
    if (was_up) {
        netdev_rx_redirect_clear(&wifi_netdev);
        netdev_unregister(&wifi_netdev);
        pr_info("wifi: wlan0 down tx=%lu rx=%lu\n",
                (unsigned long)wifi_net_tx_count, (unsigned long)wifi_net_rx_count);
    }
}

void wifi_radio_register(const char *name, const struct wifi_radio_ops *ops)
{
    u64 flags = spin_lock_irqsave(&wifi_lock);

    if (wifi_present) {
        spin_unlock_irqrestore(&wifi_lock, flags);
        return;
    }
    wifi_ops = ops;
    wifi_present = true;
    wifi_state = WIFI_STATE_DISCONNECTED;
    wifi_scanning = false;
    wifi_ap_count = 0;
    wifi_ssid[0] = 0;
    wifi_error[0] = 0;
    snprintf(wifi_radio_name, sizeof(wifi_radio_name), "%s",
             name ? name : "WiFi radio");
    spin_unlock_irqrestore(&wifi_lock, flags);
    pr_info("wifi: radio %s\n", name ? name : "WiFi radio");
}

void wifi_radio_unregister(void)
{
    u64 flags;

    wifi_net_down();
    flags = spin_lock_irqsave(&wifi_lock);
    wifi_present = false;
    wifi_ops = NULL;
    wifi_state = WIFI_STATE_DISCONNECTED;
    wifi_scanning = false;
    wifi_ap_count = 0;
    wifi_ssid[0] = 0;
    wifi_error[0] = 0;
    wifi_radio_name[0] = 0;
    spin_unlock_irqrestore(&wifi_lock, flags);
    pr_info("wifi: radio removed\n");
}

bool wifi_radio_present(void)
{
    return wifi_present;
}

void wifi_scan_started(void)
{
    u64 flags = spin_lock_irqsave(&wifi_lock);

    wifi_scanning = true;
    wifi_ap_count = 0;
    wifi_scan_serial++;
    spin_unlock_irqrestore(&wifi_lock, flags);
}

void wifi_scan_note(const char *ssid, s8 rssi, u8 security)
{
    u64 flags;
    u32 i;

    if (!ssid || !ssid[0])
        return;
    flags = spin_lock_irqsave(&wifi_lock);
    for (i = 0; i < wifi_ap_count; i++) {
        if (!strcmp(wifi_aps[i].ssid, ssid)) {
            wifi_aps[i].rssi = rssi;
            wifi_aps[i].security = security;
            spin_unlock_irqrestore(&wifi_lock, flags);
            return;
        }
    }
    if (wifi_ap_count < WIFI_MAX_APS) {
        memset(&wifi_aps[wifi_ap_count], 0, sizeof(wifi_aps[wifi_ap_count]));
        strlcpy(wifi_aps[wifi_ap_count].ssid, ssid,
                sizeof(wifi_aps[wifi_ap_count].ssid));
        wifi_aps[wifi_ap_count].rssi = rssi;
        wifi_aps[wifi_ap_count].security = security;
        wifi_ap_count++;
    }
    spin_unlock_irqrestore(&wifi_lock, flags);
}

void wifi_scan_finished(void)
{
    u64 flags = spin_lock_irqsave(&wifi_lock);

    wifi_scanning = false;
    spin_unlock_irqrestore(&wifi_lock, flags);
    pr_info("wifi: scan complete aps=%u\n", wifi_ap_count);
}

int wifi_connect_start(const char *ssid, const char *pass, char *err, usize cap)
{
    const struct wifi_radio_ops *ops;
    char local_ssid[WIFI_SSID_MAX + 1];
    char local_pass[64];
    char local_err[96];
    u64 flags;
    int rc = -ENODEV;

    if (!ssid || !ssid[0] || strlen(ssid) > WIFI_SSID_MAX) {
        if (err && cap)
            snprintf(err, cap, "invalid SSID");
        return -EINVAL;
    }
    strlcpy(local_ssid, ssid, sizeof(local_ssid));
    strlcpy(local_pass, pass ? pass : "", sizeof(local_pass));
    local_err[0] = 0;
    flags = spin_lock_irqsave(&wifi_lock);
    if (!wifi_present || !wifi_ops || !wifi_ops->connect) {
        snprintf(wifi_error, sizeof(wifi_error), "no Wi-Fi adapter detected");
        spin_unlock_irqrestore(&wifi_lock, flags);
        if (err && cap)
            snprintf(err, cap, "no Wi-Fi adapter detected");
        return -ENODEV;
    }
    ops = wifi_ops;
    wifi_state = WIFI_STATE_CONNECTING;
    wifi_ssid[0] = 0;
    wifi_error[0] = 0;
    spin_unlock_irqrestore(&wifi_lock, flags);

    rc = ops->connect(local_ssid, local_pass, local_err, sizeof(local_err));

    flags = spin_lock_irqsave(&wifi_lock);
    if (rc == 0) {
        wifi_state = WIFI_STATE_CONNECTED;
        strlcpy(wifi_ssid, local_ssid, sizeof(wifi_ssid));
        {
            u32 i;

            wifi_security = 0;
            for (i = 0; i < wifi_ap_count; i++)
                if (!strcmp(wifi_aps[i].ssid, local_ssid))
                    wifi_security = wifi_aps[i].security;
        }
        strlcpy(wifi_error, "connected", sizeof(wifi_error));
    } else {
        wifi_state = WIFI_STATE_DISCONNECTED;
        strlcpy(wifi_error, local_err[0] ? local_err :
                "authentication failed", sizeof(wifi_error));
    }
    spin_unlock_irqrestore(&wifi_lock, flags);
    if (err && cap)
        snprintf(err, cap, "%s", local_err[0] ? local_err :
                 (rc == 0 ? "connected" : "authentication failed"));
    if (rc == 0)
        wifi_net_up();
    else
        wifi_net_down();
    pr_info("wifi: connect %s -> %s\n", local_ssid,
            rc == 0 ? "ok" : wifi_error);
    return rc;
}

void wifi_disconnect(void)
{
    const struct wifi_radio_ops *ops;
    u64 flags = spin_lock_irqsave(&wifi_lock);

    ops = wifi_ops;
    wifi_state = WIFI_STATE_DISCONNECTED;
    wifi_ssid[0] = 0;
    wifi_security = 0;
    strlcpy(wifi_error, "disconnected", sizeof(wifi_error));
    spin_unlock_irqrestore(&wifi_lock, flags);
    wifi_net_down();
    if (ops && ops->disconnect)
        ops->disconnect();
    pr_info("wifi: disconnected\n");
}

usize wifi_proc_dump(char *buf, usize cap)
{
    usize off = 0;
    u64 flags = spin_lock_irqsave(&wifi_lock);
    const char *state = "disconnected";

    if (!wifi_present) {
        off = (usize)snprintf(buf, cap, "present=0\nwlan_tx=0 wlan_rx=0\n");
        if (off < cap && wifi_fwtest_rc != -9999)
            off += (usize)snprintf(buf + off, cap - off,
                                   "fwtest_name=%s fwtest_rc=%d "
                                   "fwtest_bytes=%lu\n",
                                   wifi_fwtest_name, wifi_fwtest_rc,
                                   (unsigned long)wifi_fwtest_bytes);
        spin_unlock_irqrestore(&wifi_lock, flags);
        if (off < cap)
            off += wifi_pci_proc_dump(buf + off, cap - off);
        else
            off = cap;
        return off;
    }
    if (wifi_scanning)
        state = "scanning";
    else if (wifi_state == WIFI_STATE_CONNECTING)
        state = "connecting";
    else if (wifi_state == WIFI_STATE_CONNECTED)
        state = "connected";
    off += (usize)snprintf(buf + off, off < cap ? cap - off : 0,
                           "present=1\nradio=%s\nstate=%s\nscanning=%u\n"
                           "ssid=%s\nsecurity=%u\nerror=%s\n"
                           "netdev=%s wlan_tx=%lu wlan_rx=%lu\n",
                           wifi_radio_name, state, wifi_scanning ? 1u : 0u,
                           wifi_ssid, (unsigned)wifi_security, wifi_error,
                           wifi_netdev_up ? "wlan0" : "none",
                           (unsigned long)wifi_net_tx_count,
                           (unsigned long)wifi_net_rx_count);
    for (u32 i = 0; i < wifi_ap_count && off < cap; i++) {
        off += (usize)snprintf(buf + off, cap - off,
                               "ap %u %d %s\n",
                               (unsigned)wifi_aps[i].security,
                               (int)wifi_aps[i].rssi, wifi_aps[i].ssid);
    }
    if (off < cap && wifi_fwtest_rc != -9999)
        off += (usize)snprintf(buf + off, cap - off,
                               "fwtest_name=%s fwtest_rc=%d fwtest_bytes=%lu\n",
                               wifi_fwtest_name, wifi_fwtest_rc,
                               (unsigned long)wifi_fwtest_bytes);
    spin_unlock_irqrestore(&wifi_lock, flags);
    if (off < cap)
        off += wifi_pci_proc_dump(buf + off, cap - off);
    else
        off = cap;
    return off;
}

static int wifi_do_scan(void)
{
    const struct wifi_radio_ops *ops;
    u64 flags;
    int rc;

    flags = spin_lock_irqsave(&wifi_lock);
    ops = wifi_ops;
    if (!wifi_present || !ops || !ops->scan) {
        snprintf(wifi_error, sizeof(wifi_error), "no Wi-Fi adapter detected");
        spin_unlock_irqrestore(&wifi_lock, flags);
        return -ENODEV;
    }
    spin_unlock_irqrestore(&wifi_lock, flags);
    rc = ops->scan();
    if (rc != 0) {
        flags = spin_lock_irqsave(&wifi_lock);
        strlcpy(wifi_error, "scan failed", sizeof(wifi_error));
        wifi_scanning = false;
        spin_unlock_irqrestore(&wifi_lock, flags);
    }
    return rc;
}

int wifi_proc_command(const char *cmd, usize len)
{
    char line[160];
    usize n = len;

    if (!cmd || !n)
        return -EINVAL;
    while (n && (cmd[n - 1] == '\n' || cmd[n - 1] == '\r' ||
                 cmd[n - 1] == ' ' || cmd[n - 1] == '\t'))
        n--;
    if (!n || n >= sizeof(line))
        return -EINVAL;
    memcpy(line, cmd, n);
    line[n] = 0;
    if (!strcmp(line, "scan"))
        return wifi_do_scan();
    if (!strncmp(line, "fwtest ", 7)) {
        char name[128];
        void *fw = NULL;
        usize len = 0;
        int rc;

        snprintf(name, sizeof(name), "%s", line + 7);
        rc = wifi_firmware_load(name, &fw, &len);
        if (rc == 0)
            wifi_firmware_free(fw);
        {
            u64 flags = spin_lock_irqsave(&wifi_lock);

            snprintf(wifi_fwtest_name, sizeof(wifi_fwtest_name), "%s", name);
            wifi_fwtest_rc = rc;
            wifi_fwtest_bytes = rc == 0 ? len : 0;
            spin_unlock_irqrestore(&wifi_lock, flags);
        }
        pr_info("wifi: fwtest name=%s rc=%d bytes=%lu\n", name, rc,
                (unsigned long)(rc == 0 ? len : 0));
        return rc;
    }
    if (!strcmp(line, "disconnect")) {
        wifi_disconnect();
        return 0;
    }
    if (!strcmp(line, "simon"))
        return wifi_sim_attach();
    if (!strcmp(line, "simoff")) {
        wifi_sim_detach();
        return 0;
    }
    if (!strncmp(line, "connect ", 8)) {
        char ssid_buf[WIFI_SSID_MAX + 1];
        char pass_buf[64];
        char err[96];
        char *p = line + 8;
        int i = 0;
        int rc;

        while (*p == ' ' || *p == '\t')
            p++;
        while (*p && *p != ' ' && *p != '\t' && i < WIFI_SSID_MAX)
            ssid_buf[i++] = *p++;
        ssid_buf[i] = 0;
        while (*p == ' ' || *p == '\t')
            p++;
        i = 0;
        while (*p && *p != ' ' && *p != '\t' && i < 63)
            pass_buf[i++] = *p++;
        pass_buf[i] = 0;
        err[0] = 0;
        rc = wifi_connect_start(ssid_buf, pass_buf, err, sizeof(err));
        return rc;
    }
    return -EINVAL;
}
