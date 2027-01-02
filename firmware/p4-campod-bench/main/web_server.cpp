#include "web_server.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

#include "esp_eth.h"
#include "esp_eth_mac_esp.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_mac.h"
#include "esp_netif.h"

#include "card.hpp"
#include "heartbeat.hpp"
#include "log.hpp"
#include "recorder.hpp"
#include "stream_format.hpp"

// Ethernet as Olimex's own example sets it up for this board: the P4's EMAC with IDF's default
// P4 pins (MDC 31, MDIO 52, RMII reference clock in on GPIO50), the IP101GRR PHY at address 1
// with its reset on GPIO51, driven by IDF's generic IEEE 802.3 PHY driver.
static constexpr int kPhyAddress = 1, kPhyReset = 51;

// An open file, closed when it goes.
class File {
   public:
    explicit File(const std::string &path) : fd_(open(path.c_str(), O_RDONLY)) {}
    ~File()
    {
        if (fd_ >= 0) {
            close(fd_);
        }
    }
    File(const File &) = delete;
    operator int() const { return fd_; }

   private:
    int fd_;
};

static esp_err_t not_found(httpd_req_t *req, const char *why)
{
    httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, why);
    return ESP_OK;
}

static esp_err_t open_failed(httpd_req_t *req)
{
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "open failed");
    return ESP_OK;
}

static esp_err_t finish(httpd_req_t *req) { return httpd_resp_send_chunk(req, nullptr, 0); }

// The buffer is static: safe while the server runs one worker task, as HTTPD_DEFAULT_CONFIG sets it.
static esp_err_t send_range(httpd_req_t *req, int fd, off_t offset, off_t bytes)
{
    static char buf[32 * 1024];
    if (lseek(fd, offset, SEEK_SET) != offset) {
        return ESP_FAIL;
    }
    esp_err_t err = ESP_OK;
    while (err == ESP_OK && bytes > 0) {
        ssize_t n = read(fd, buf, std::min<off_t>(bytes, sizeof(buf)));
        if (n <= 0) {
            break;
        }
        err = httpd_resp_send_chunk(req, buf, n);
        bytes -= n;
    }
    return err;
}

static esp_err_t send_log(httpd_req_t *req, int fd)
{
    struct Sender final : stream::Visitor {
        httpd_req_t *req;
        int fd;
        void log(off_t text, uint32_t bytes) override { send_range(req, fd, text, bytes); }
    } sender;
    sender.req = req;
    sender.fd = fd;
    httpd_resp_set_type(req, "text/plain");
    stream::walk(fd, &sender);
    return finish(req);
}

static esp_err_t send_listing(httpd_req_t *req, int fd)
{
    struct Lister final : stream::Visitor {
        httpd_req_t *req;
        void commit(const stream::Commit &c) override
        {
            for (int p = 0; c.fate == stream::kGood && p < 4; p++) {
                char line[64];
                const int n = snprintf(line, sizeof(line), "%03lu_%s.jpg %lu\n", (unsigned long)c.frame,
                                       stream::kPlaneNames[p], (unsigned long)c.bytes[p]);
                httpd_resp_send_chunk(req, line, n);
            }
        }
    } lister;
    lister.req = req;
    httpd_resp_set_type(req, "text/plain");
    stream::Extent e = stream::walk(fd, &lister);
    char line[48];
    httpd_resp_send_chunk(req, line, snprintf(line, sizeof(line), "log.txt %lu\n", (unsigned long)e.log_bytes));
    return finish(req);
}

static bool exists(const std::string &path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

// <recording>/ lists its planes and its log, <recording>/NNN_P.jpg is one plane, and <recording>/log.txt
// the log's text in order. None of them is on the card as such.
static esp_err_t send_view(httpd_req_t *req, const std::string &path)
{
    if (exists(path + ".p4s")) {
        File f(path + ".p4s");
        return f < 0 ? open_failed(req) : send_listing(req, f);
    }
    const size_t slash = path.rfind('/');
    const std::string recording = path.substr(0, slash) + ".p4s", name = path.substr(slash + 1);
    const auto plane = stream::parse_plane_name(name.c_str());
    if (!exists(recording) || (name != "log.txt" && !plane)) {
        return not_found(req, "no such file");
    }
    File f(recording);
    if (f < 0) {
        return open_failed(req);
    }
    if (!plane) {
        return send_log(req, f);
    }
    auto at = stream::find_plane(f, plane->frame, plane->plane);
    if (!at) {
        return not_found(req, "no such plane in the stream");
    }
    httpd_resp_set_type(req, "image/jpeg");
    esp_err_t err = send_range(req, f, at->offset, at->bytes);
    return err == ESP_OK ? finish(req) : err;
}

// One "name size" line each, directories marked with a trailing /.
static esp_err_t send_directory(httpd_req_t *req, const std::string &path)
{
    httpd_resp_set_type(req, "text/plain");
    if (DIR *d = opendir(path.c_str())) {
        while (const dirent *e = readdir(d)) {
            struct stat st = {};
            const bool dir = stat((path + "/" + e->d_name).c_str(), &st) == 0 && S_ISDIR(st.st_mode);
            const std::string line =
                std::string(e->d_name) + (dir ? "/ 0" : " " + std::to_string((long)st.st_size)) + "\n";
            httpd_resp_send_chunk(req, line.data(), line.size());
        }
        closedir(d);
    }
    return finish(req);
}

static esp_err_t send_file(httpd_req_t *req, const std::string &path, off_t size)
{
    File f(path);
    if (f < 0) {
        return open_failed(req);
    }
    httpd_resp_set_type(req, "application/octet-stream");
    if (path.ends_with(".p4s")) {
        size = stream::walk(f).end;  // it is reserved to its full size
    }
    esp_err_t err = send_range(req, f, 0, size);
    return err == ESP_OK ? finish(req) : err;
}

static esp_err_t on_get(httpd_req_t *req)
{
    if (((const Recorder *)req->user_ctx)->heartbeat() & Heartbeat::kRecording) {
        httpd_resp_set_status(req, "409 Conflict");
        return httpd_resp_sendstr(req, "recording\n");
    }
    std::string path = std::string(CARD_MOUNT) + req->uri;
    path.resize(std::min(path.size(), path.find('?')));
    if (path.size() > strlen(CARD_MOUNT) && path.back() == '/') {
        path.pop_back();
    }
    if (path.find("..") != std::string::npos) {
        return not_found(req, "no such file");
    }
    struct stat st;
    if (stat(path.c_str(), &st) != 0) {
        return send_view(req, path);
    }
    return S_ISDIR(st.st_mode) ? send_directory(req, path) : send_file(req, path, st.st_size);
}

static void on_got_ip(void *, esp_event_base_t, int32_t, void *data)
{
    const auto *e = (const ip_event_got_ip_t *)data;
    g_log.result("RESULT test=\"ethernet\" ip=" IPSTR " serving=" CARD_MOUNT, IP2STR(&e->ip_info.ip));
}

static bool ethernet_start()
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_config_t netif_cfg = ESP_NETIF_DEFAULT_ETH();
    esp_netif_t *netif = esp_netif_new(&netif_cfg);
    eth_mac_config_t mac_cfg = ETH_MAC_DEFAULT_CONFIG();
    eth_esp32_emac_config_t emac_cfg = ETH_ESP32_EMAC_DEFAULT_CONFIG();
    eth_phy_config_t phy_cfg = ETH_PHY_DEFAULT_CONFIG();
    phy_cfg.phy_addr = kPhyAddress;
    phy_cfg.reset_gpio_num = kPhyReset;
    esp_eth_mac_t *mac = esp_eth_mac_new_esp32(&emac_cfg, &mac_cfg);
    esp_eth_phy_t *phy = esp_eth_phy_new_generic(&phy_cfg);
    esp_eth_config_t eth_cfg = ETH_DEFAULT_CONFIG(mac, phy);
    esp_eth_handle_t eth = nullptr;
    if (!mac || !phy || esp_eth_driver_install(&eth_cfg, &eth) != ESP_OK) {
        g_log.result("RESULT test=\"ethernet\" failed=\"driver install\"");
        return false;
    }
    ESP_ERROR_CHECK(esp_netif_attach(netif, esp_eth_new_netif_glue(eth)));
    // The DHCP request carries a hostname (option 12), campod-p4- and the last three bytes of the
    // board's Ethernet MAC, so the network's DHCP server can put it in DNS and each board's name is its own.
    uint8_t m[6] = {};
    esp_read_mac(m, ESP_MAC_ETH);
    char host[32];
    snprintf(host, sizeof(host), "campod-p4-%02x%02x%02x", m[3], m[4], m[5]);
    ESP_ERROR_CHECK(esp_netif_set_hostname(netif, host));
    g_log.result("RESULT test=\"ethernet\" hostname=%s mac=%02x:%02x:%02x:%02x:%02x:%02x", host, m[0], m[1], m[2],
                 m[3], m[4], m[5]);
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, on_got_ip, nullptr));
    ESP_ERROR_CHECK(esp_eth_start(eth));
    return true;
}

void web_server_start(const Recorder &recorder)
{
    if (!ethernet_start()) {
        return;
    }
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    cfg.stack_size = 8192;
    httpd_handle_t server = nullptr;
    if (httpd_start(&server, &cfg) != ESP_OK) {
        g_log.result("RESULT test=\"http\" failed=\"start\"");
        return;
    }
    httpd_uri_t get = {};
    get.uri = "/*";
    get.method = HTTP_GET;
    get.handler = on_get;
    get.user_ctx = (void *)&recorder;
    httpd_register_uri_handler(server, &get);
}
