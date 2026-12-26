/* wifi_port.c - WIFISET-V1 device runtime (ESP-IDF side; WIFISET-V1 v0.5.3).
 *
 * SoftAP + httpd + captive DNS + STA join + NVS wifi credentials.  The
 * state decisions, timers and every `wf:` log line live in wifi_sm.c; this
 * file only executes the actions (wf_take_acts) and feeds events back.
 */
#include "sdkconfig.h"

#include <stdio.h>
#include <string.h>

#include "wifi_port.h"
#include "app_render.h"

#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs.h"

#include "lwip/ip_addr.h"
#include "lwip/pbuf.h"
#include "lwip/udp.h"

static const char *TAG = "mochi";

#define WIFI_NVS_NS   "wifi"
#define WIFI_NVS_SSID "ssid"
#define WIFI_NVS_PASS "pass"
#define WIFI_AP_CHANNEL 1

/* ------------------------------ scratch ---------------------------------- */

static wf_ctx_t *s_wf;          /* the one WiFi Setting context           */
static httpd_handle_t s_http;
static struct udp_pcb *s_dns;
static esp_netif_t *s_ap_netif;
static esp_netif_t *s_sta_netif;
static esp_event_handler_instance_t s_inst_wifi;
static esp_event_handler_instance_t s_inst_ip;
static bool s_inited;            /* netif/event loop/esp_wifi_init done   */
static bool s_started;           /* esp_wifi_start() done, not stopped    */
static bool s_handlers;
static uint32_t s_ap_heap;
static uint32_t s_httpd_heap;
static bool s_qr_log_pending;    /* log qr draw ms + heap after next QR   */

/* event mailbox: written by the Wi-Fi event task, drained by wifiset_poll */
static volatile uint8_t s_ap_count;
static volatile int s_ev_ap_conn = -1;
static volatile int s_ev_ap_disc = -1;
static volatile uint32_t s_ev_ip;
static volatile bool s_ev_got_ip;
static volatile bool s_ev_sta_disc;
static volatile int s_ev_reason;

/* POST mailbox: written by the httpd task, drained by wifiset_poll */
static volatile bool s_post_pending;
static char s_post_ssid[WF_SSID_MAX + 1];
static char s_post_pass[WF_PASS_MAX + 1];
static uint8_t s_post_ssid_len;
static uint8_t s_post_pass_len;

/* httpd static scratch (keeps the 4 KiB httpd stack light) */
static char s_body[600];
static char s_path[72];
static char s_field_ssid[96];
static char s_field_pass[96];

/* fault injection (test-only, never in a release build) */
#if defined(CONFIG_WIFISET_FAULT_STA_PASS) || \
    defined(CONFIG_WIFISET_FAULT_STA_NOTFOUND) || \
    defined(CONFIG_WIFISET_FAULT_STA_OTHER)
#define WIFISET_FAULT_INJECT 1
#else
#define WIFISET_FAULT_INJECT 0
#endif

#if WIFISET_FAULT_INJECT
static bool s_fault_armed;
static uint32_t s_fault_due_ms;
/* Symbol name for the release `nm` check (must be absent from release). */
void wifiset_fault_sta_arm(uint32_t now_ms);
void wifiset_fault_sta_arm(uint32_t now_ms)
{
    s_fault_armed = true;
    s_fault_due_ms = now_ms + 300u;
}
#endif

/* --------------------------- heap helpers -------------------------------- */

static uint32_t h_free(void)
{
    return (uint32_t)esp_get_free_heap_size();
}

static uint32_t h_largest(void)
{
    return (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL |
                                                       MALLOC_CAP_8BIT);
}

static uint32_t h_min(void)
{
    return (uint32_t)esp_get_minimum_free_heap_size();
}

/* ------------------------------ NVS wifi --------------------------------- */

static bool nvs_save_wifi(const char *ssid, size_t ssid_len, const char *pass,
                          size_t pass_len)
{
    nvs_handle_t h;
    if (nvs_open(WIFI_NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    char sb[WF_SSID_MAX + 1];
    char pb[WF_PASS_MAX + 1];
    memcpy(sb, ssid, ssid_len);
    sb[ssid_len] = '\0';
    memcpy(pb, pass, pass_len);
    pb[pass_len] = '\0';
    esp_err_t err = nvs_set_str(h, WIFI_NVS_SSID, sb);
    if (err == ESP_OK) {
        err = nvs_set_str(h, WIFI_NVS_PASS, pb);
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err == ESP_OK;
}

bool wifiset_boot(wf_ctx_t *c)
{
    s_wf = c;
    char ssid[WF_SSID_MAX + 1];
    char pass[WF_PASS_MAX + 1];
    bool has = false;
    size_t slen = 0;
    memset(ssid, 0, sizeof ssid);
    memset(pass, 0, sizeof pass);

    nvs_handle_t h;
    if (nvs_open(WIFI_NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        wf_boot_load(c, false, NULL, 0);
        return false;
    }
    size_t sl = sizeof ssid;
    size_t pl = sizeof pass;
    esp_err_t e1 = nvs_get_str(h, WIFI_NVS_SSID, ssid, &sl);
    esp_err_t e2 = nvs_get_str(h, WIFI_NVS_PASS, pass, &pl);
    nvs_close(h);
    if (e1 == ESP_OK && e2 == ESP_OK && sl >= 1 && (sl - 1) <= WF_SSID_MAX &&
        (sl - 1) > 0 && pl >= 1) {
        has = true;
        slen = sl - 1;
    }
    wf_boot_load(c, has, ssid, slen);
    return has;
}

/* --------------------------- Wi-Fi event task ---------------------------- */

static void wifi_evt(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_AP_STACONNECTED) {
            if (s_ap_count < 250u) {
                s_ap_count++;
            }
            s_ev_ap_conn = (int)s_ap_count;
        } else if (id == WIFI_EVENT_AP_STADISCONNECTED) {
            if (s_ap_count > 0u) {
                s_ap_count--;
            }
            s_ev_ap_disc = (int)s_ap_count;
        } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
            const wifi_event_sta_disconnected_t *d =
                (const wifi_event_sta_disconnected_t *)data;
            s_ev_reason = (d != NULL) ? (int)d->reason : -1;
            s_ev_sta_disc = true;
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = (const ip_event_got_ip_t *)data;
        if (e != NULL) {
            s_ev_ip = e->ip_info.ip.addr;
            s_ev_got_ip = true;
        }
    }
}

/* ------------------------------ captive DNS ------------------------------ */

static uint8_t s_dns_buf[512];

static void dns_recv(void *arg, struct udp_pcb *pcb, struct pbuf *p,
                     const ip_addr_t *addr, u16_t port)
{
    (void)arg;
    if (p == NULL) {
        return;
    }
    if (p->tot_len < 12 || p->tot_len > sizeof s_dns_buf) {
        pbuf_free(p);
        return;
    }
    uint16_t len = pbuf_copy_partial(p, s_dns_buf, p->tot_len, 0);
    pbuf_free(p);
    if (len < 12) {
        return;
    }
    /* walk the QNAME (labels) to find QTYPE/QCLASS */
    int off = 12;
    bool ok = false;
    while (off < (int)len) {
        uint8_t l = s_dns_buf[off];
        if (l == 0u) {
            off++;
            ok = true;
            break;
        }
        if ((l & 0xC0u) != 0u || off + 1 + (int)l > (int)len) {
            return;                  /* compressed/odd question: ignore */
        }
        off += 1 + (int)l;
    }
    if (!ok || off + 4 > (int)len) {
        return;
    }
    int qend = off + 4;
    if (qend + 16 > (int)sizeof s_dns_buf) {
        return;
    }
    /* answer every query with A 192.168.4.1 (captive portal, SPEC §4.3) */
    s_dns_buf[2] = 0x81u;            /* QR = 1, opcode 0         */
    s_dns_buf[3] = 0x80u;            /* RA = 1, RD copied        */
    s_dns_buf[6] = 0x00u;
    s_dns_buf[7] = 0x01u;            /* ANCOUNT = 1              */
    s_dns_buf[8] = 0x00u;
    s_dns_buf[9] = 0x00u;            /* NSCOUNT = 0              */
    s_dns_buf[10] = 0x00u;
    s_dns_buf[11] = 0x00u;           /* ARCOUNT = 0              */
    int o = qend;
    s_dns_buf[o++] = 0xC0u;
    s_dns_buf[o++] = 0x0Cu;          /* pointer to the QNAME at 12 */
    s_dns_buf[o++] = 0x00u;
    s_dns_buf[o++] = 0x01u;          /* TYPE A                   */
    s_dns_buf[o++] = 0x00u;
    s_dns_buf[o++] = 0x01u;          /* CLASS IN                 */
    s_dns_buf[o++] = 0x00u;
    s_dns_buf[o++] = 0x00u;
    s_dns_buf[o++] = 0x00u;
    s_dns_buf[o++] = 60u;            /* TTL 60                   */
    s_dns_buf[o++] = 0x00u;
    s_dns_buf[o++] = 0x04u;          /* RDLENGTH 4               */
    s_dns_buf[o++] = 192u;
    s_dns_buf[o++] = 168u;
    s_dns_buf[o++] = 4u;
    s_dns_buf[o++] = 1u;
    struct pbuf *r = pbuf_alloc(PBUF_TRANSPORT, (u16_t)o, PBUF_RAM);
    if (r == NULL) {
        return;
    }
    pbuf_take(r, s_dns_buf, (u16_t)o);
    udp_sendto(pcb, r, addr, port);
    pbuf_free(r);
}

static bool dns_start(void)
{
    s_dns = udp_new();
    if (s_dns == NULL) {
        return false;
    }
    if (udp_bind(s_dns, IP_ADDR_ANY, 53) != ERR_OK) {
        udp_remove(s_dns);
        s_dns = NULL;
        return false;
    }
    udp_recv(s_dns, dns_recv, NULL);
    return true;
}

static void dns_stop(void)
{
    if (s_dns != NULL) {
        udp_remove(s_dns);
        s_dns = NULL;
    }
}

/* ------------------------------ HTTP page -------------------------------- */

static const char PAGE_HTML[] =
    "<!doctype html><html><head><meta charset=utf-8>"
    "<meta name=viewport content=\"width=device-width\">"
    "<title>WiFi Setting</title></head><body>"
    "<h3>WiFi Setting</h3>"
    "<form method=POST action=/wifi>"
    "SSID <input name=ssid maxlength=32 size=24 required><br>"
    "Password <input name=pass type=password maxlength=64 size=24><br>"
    "<button>Save and connect</button></form>"
    "<p>Only 2.4 GHz Wi-Fi is supported. 僅支援 2.4 GHz。</p>"
    "</body></html>";

static void req_path(const httpd_req_t *req, char *out, size_t cap)
{
    const char *u = req->uri;
    size_t n = 0;
    while (u[n] != '\0' && u[n] != '?' && n + 1 < cap) {
        out[n] = u[n];
        n++;
    }
    out[n] = '\0';
}

static esp_err_t h_root(httpd_req_t *req)
{
    (void)req;
    wf_log_route(s_wf, "/", 200);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, PAGE_HTML, HTTPD_RESP_USE_STRLEN);
}

static int hexval(char ch)
{
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return ch - 'a' + 10;
    }
    if (ch >= 'A' && ch <= 'F') {
        return ch - 'A' + 10;
    }
    return -1;
}

/* url-decode src[0..n) into dst; returns the decoded length (capped). */
static size_t url_decode(const char *src, size_t n, char *dst, size_t cap)
{
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        char c = src[i];
        char out = c;
        if (c == '+') {
            out = ' ';
        } else if (c == '%' && i + 2 < n) {
            int hi = hexval(src[i + 1]);
            int lo = hexval(src[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out = (char)((hi << 4) | lo);
                i += 2;
            }
        }
        if (o + 1 < cap) {
            dst[o++] = out;
        }
    }
    dst[o] = '\0';
    return o;
}

/* find `key=` in the urlencoded body and decode its value; returns the
 * decoded length, or 0 when the field is missing. */
static size_t form_field(const char *body, size_t blen, const char *key,
                         char *out, size_t cap)
{
    size_t klen = strlen(key);
    out[0] = '\0';
    size_t i = 0;
    while (i < blen) {
        size_t start = i;
        while (i < blen && body[i] != '&') {
            i++;
        }
        size_t tlen = i - start;
        const char *tok = body + start;
        if (tlen > klen && strncmp(tok, key, klen) == 0 && tok[klen] == '=') {
            return url_decode(tok + klen + 1, tlen - klen - 1, out, cap);
        }
        i++;                       /* skip '&' */
    }
    return 0;
}

static esp_err_t h_wifi_get(httpd_req_t *req)
{
    wf_log_route(s_wf, "/wifi", 405);
    httpd_resp_send_err(req, HTTPD_405_METHOD_NOT_ALLOWED, "POST only");
    return ESP_OK;
}

static esp_err_t h_wifi_post(httpd_req_t *req)
{
    int len = (int)req->content_len;
    if (len <= 0 || len >= (int)sizeof s_body) {
        wf_log_route(s_wf, "/wifi", 400);
        wf_log_form_bad(s_wf, "long_ssid");
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad form");
        return ESP_OK;
    }
    int got = 0;
    while (got < len) {
        int r = httpd_req_recv(req, s_body + got, (size_t)(len - got));
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (r <= 0) {
            wf_log_route(s_wf, "/wifi", 400);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "recv");
            return ESP_OK;
        }
        got += r;
    }
    s_body[len] = '\0';

    size_t sl = form_field(s_body, (size_t)len, "ssid", s_field_ssid,
                           sizeof s_field_ssid);
    size_t pl = form_field(s_body, (size_t)len, "pass", s_field_pass,
                           sizeof s_field_pass);

    const char *bad = wf_form_check(s_field_ssid, sl, s_field_pass, pl);
    if (bad != NULL) {
        wf_log_route(s_wf, "/wifi", 400);
        wf_log_form_bad(s_wf, bad);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad form");
        return ESP_OK;
    }
    if (!nvs_save_wifi(s_field_ssid, sl, s_field_pass, pl)) {
        wf_log_route(s_wf, "/wifi", 500);
        wf_log_nvs_write_fail(s_wf);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "nvs");
        return ESP_OK;
    }
    wf_log_route(s_wf, "/wifi", 200);
    wf_log_form_post(s_wf, sl, pl);
    memcpy(s_post_ssid, s_field_ssid, sl + 1);
    memcpy(s_post_pass, s_field_pass, pl + 1);
    s_post_ssid_len = (uint8_t)sl;
    s_post_pass_len = (uint8_t)pl;
    __sync_synchronize();
    s_post_pending = true;

    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, "ok");
}

/* every other path: captive probe paths 302 -> /, anything else 404 */
static esp_err_t h_any(httpd_req_t *req)
{
    req_path(req, s_path, sizeof s_path);
    static const char *const probes[] = {
        "/generate_204", "/hotspot-detect.html", "/ncsi.txt", "/connecttest.txt"
    };
    for (size_t i = 0; i < sizeof probes / sizeof probes[0]; i++) {
        if (strcmp(s_path, probes[i]) == 0) {
            wf_log_route(s_wf, s_path, 302);
            httpd_resp_set_status(req, "302 Found");
            httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
            return httpd_resp_send(req, NULL, 0);
        }
    }
    wf_log_route(s_wf, s_path, 404);
    httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "not found");
    return ESP_OK;
}

static bool http_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = 80;
    cfg.max_open_sockets = 4;
    cfg.lru_purge_enable = true;
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    if (httpd_start(&s_http, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "wf: httpd start failed");     /* not a wf: contract line */
        s_http = NULL;
        return false;
    }
    static const httpd_uri_t u_root = {
        .uri = "/", .method = HTTP_GET, .handler = h_root, .user_ctx = NULL };
    static const httpd_uri_t u_post = {
        .uri = "/wifi", .method = HTTP_POST, .handler = h_wifi_post,
        .user_ctx = NULL };
    static const httpd_uri_t u_get = {
        .uri = "/wifi", .method = HTTP_GET, .handler = h_wifi_get,
        .user_ctx = NULL };
    static const httpd_uri_t u_any_get = {
        .uri = "/*", .method = HTTP_GET, .handler = h_any, .user_ctx = NULL };
    static const httpd_uri_t u_any_post = {
        .uri = "/*", .method = HTTP_POST, .handler = h_any, .user_ctx = NULL };
    httpd_register_uri_handler(s_http, &u_root);
    httpd_register_uri_handler(s_http, &u_post);
    httpd_register_uri_handler(s_http, &u_get);
    httpd_register_uri_handler(s_http, &u_any_get);
    httpd_register_uri_handler(s_http, &u_any_post);
    return true;
}

static void http_stop(void)
{
    if (s_http != NULL) {
        httpd_stop(s_http);
        s_http = NULL;
    }
}

/* ------------------------------ Wi-Fi stack ------------------------------ */

static bool wifi_init_once(void)
{
    if (s_inited) {
        return true;
    }
    if (esp_netif_init() != ESP_OK) {
        return false;
    }
    esp_err_t e = esp_event_loop_create_default();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
        return false;
    }
    s_ap_netif = esp_netif_create_default_wifi_ap();
    s_sta_netif = esp_netif_create_default_wifi_sta();
    wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&ic) != ESP_OK) {
        return false;
    }
    e = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                            wifi_evt, NULL, &s_inst_wifi);
    if (e == ESP_OK) {
        e = esp_event_handler_instance_register(IP_EVENT, ESP_EVENT_ANY_ID,
                                                wifi_evt, NULL, &s_inst_ip);
    }
    s_handlers = (e == ESP_OK);
    s_inited = true;
    return e == ESP_OK;
}

static void wifi_teardown(void)
{
    http_stop();
    dns_stop();
    if (s_started) {
        esp_wifi_stop();
        s_started = false;
    }
    if (s_inited) {
        if (s_ap_netif != NULL) {
            esp_netif_destroy_default_wifi(s_ap_netif);
            s_ap_netif = NULL;
        }
        if (s_sta_netif != NULL) {
            esp_netif_destroy_default_wifi(s_sta_netif);
            s_sta_netif = NULL;
        }
        esp_wifi_deinit();
        s_inited = false;
    }
    if (s_handlers) {
        esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                              s_inst_wifi);
        esp_event_handler_instance_unregister(IP_EVENT, ESP_EVENT_ANY_ID,
                                              s_inst_ip);
        s_handlers = false;
    }
    s_ap_count = 0;
    s_ev_ap_conn = -1;
    s_ev_ap_disc = -1;
    s_ev_got_ip = false;
    s_ev_sta_disc = false;
}

static void ap_start_flow(wf_ctx_t *c, uint32_t now_ms)
{
    if (!wifi_init_once()) {
        ESP_LOGE(TAG, "wf: wifi init failed");
        return;
    }
    http_stop();
    dns_stop();
    if (s_started) {
        esp_wifi_stop();
        s_started = false;
    }
    if (esp_wifi_set_mode(WIFI_MODE_AP) != ESP_OK) {
        ESP_LOGE(TAG, "wf: set_mode AP failed");
        return;
    }
    wifi_config_t ap;
    memset(&ap, 0, sizeof ap);
    size_t n = strlen(c->ap_ssid);
    memcpy(ap.ap.ssid, c->ap_ssid, n);
    ap.ap.ssid_len = (uint8_t)n;
    ap.ap.channel = WIFI_AP_CHANNEL;
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    size_t pn = strlen(c->ap_pass);
    memcpy(ap.ap.password, c->ap_pass, pn);
    ap.ap.max_connection = 1;
    ap.ap.pmf_cfg.required = false;
    if (esp_wifi_set_config(WIFI_IF_AP, &ap) != ESP_OK) {
        ESP_LOGE(TAG, "wf: ap config failed");
        return;
    }
    if (esp_wifi_start() != ESP_OK) {
        ESP_LOGE(TAG, "wf: ap start failed");
        return;
    }
    s_started = true;
    wf_ap_started(c, now_ms, WIFI_AP_CHANNEL);
    s_ap_heap = h_free();                 /* ap= : after AP up, before httpd */
    http_start();
    dns_start();
    s_httpd_heap = h_free();               /* httpd= : httpd + captive DNS    */
    s_qr_log_pending = true;               /* next QR paint logs ms + heap   */
}

static void sta_start_flow(wf_ctx_t *c)
{
    if (!s_inited) {
        if (!wifi_init_once()) {
            return;
        }
    }
    if (s_started) {
        esp_wifi_stop();
        s_started = false;
    }
    if (esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK) {
        ESP_LOGE(TAG, "wf: set_mode STA failed");
        return;
    }
    wifi_config_t sta;
    memset(&sta, 0, sizeof sta);
    memcpy(sta.sta.ssid, c->ssid, c->ssid_len);
    memcpy(sta.sta.password, c->pass, c->pass_len);
    if (esp_wifi_set_config(WIFI_IF_STA, &sta) != ESP_OK) {
        ESP_LOGE(TAG, "wf: sta config failed");
        return;
    }
    if (esp_wifi_start() != ESP_OK) {
        ESP_LOGE(TAG, "wf: sta start failed");
        return;
    }
    s_started = true;
#if WIFISET_FAULT_INJECT
    wifiset_fault_sta_arm((uint32_t)(esp_timer_get_time() / 1000));
#else
    esp_wifi_connect();
#endif
}

void wifiset_on_enter(wf_ctx_t *c)
{
    (void)c;
    /* pre sample: after ble_stop, before esp_wifi_init (SPEC §4.5) */
    wf_set_pre(s_wf, h_free(), h_largest());
}

void wifiset_apply_acts(wf_ctx_t *c, uint32_t now_ms)
{
    s_wf = c;
    uint32_t acts = wf_take_acts(c);
    if (acts & WF_ACT_AP_STOP) {
        http_stop();
        dns_stop();
        if (s_started) {
            esp_wifi_stop();
            s_started = false;
        }
    }
    if (acts & WF_ACT_AP_START) {
        ap_start_flow(c, now_ms);
    }
    if (acts & WF_ACT_STA_START) {
        sta_start_flow(c);
    }
    if (acts & WF_ACT_RADIO_OFF) {
        wifi_teardown();
        wf_set_post(c, h_free(), h_largest());
        wf_log_heap_leave(c, h_min());
    }
}

void wifiset_poll(wf_ctx_t *c, uint32_t now_ms)
{
    s_wf = c;
    int cur;
    if (s_ev_ap_conn >= 0) {
        cur = s_ev_ap_conn;
        s_ev_ap_conn = -1;
        wf_client_connected(c, (uint8_t)cur);
    }
    if (s_ev_ap_disc >= 0) {
        cur = s_ev_ap_disc;
        s_ev_ap_disc = -1;
        wf_client_disconnected(c, (uint8_t)cur);
    }
    if (s_ev_got_ip) {
        s_ev_got_ip = false;
        esp_ip4_addr_t ip;
        ip.addr = s_ev_ip;
        char buf[16];
        esp_ip4addr_ntoa(&ip, buf, sizeof buf);
        wf_sta_ok(c, buf, now_ms);
    }
    if (s_ev_sta_disc) {
        s_ev_sta_disc = false;
        wf_sta_fail(c, s_ev_reason);
    }
#if WIFISET_FAULT_INJECT
    if (s_fault_armed && (int32_t)(now_ms - s_fault_due_ms) >= 0) {
        s_fault_armed = false;
#if defined(CONFIG_WIFISET_FAULT_STA_PASS)
        wf_sta_fail(c, 202);
#elif defined(CONFIG_WIFISET_FAULT_STA_NOTFOUND)
        wf_sta_fail(c, 201);
#else
        wf_sta_fail(c, -1);
#endif
    }
#endif
    if (s_post_pending) {
        __sync_synchronize();
        s_post_pending = false;
        wf_form_post(c, s_post_ssid, s_post_ssid_len, s_post_pass,
                     s_post_pass_len);
        wf_sta_connect(c, now_ms);
    }
}

void wifiset_paint(wf_ctx_t *c)
{
    s_wf = c;
    wifi_view_t v;
    memset(&v, 0, sizeof v);
    switch (c->scene) {
    case WF_SCENE_QR:            v.scene = WIFI_SCENE_QR;         break;
    case WF_SCENE_WAIT:          v.scene = WIFI_SCENE_WAIT;       break;
    case WF_SCENE_JOIN:          v.scene = WIFI_SCENE_JOIN;       break;
    case WF_SCENE_OK:            v.scene = WIFI_SCENE_OK;         break;
    case WF_SCENE_DONE:          v.scene = WIFI_SCENE_DONE;       break;
    case WF_SCENE_FAIL_PASS:     v.scene = WIFI_SCENE_FAIL_PASS;  break;
    case WF_SCENE_FAIL_NOTFOUND: v.scene = WIFI_SCENE_FAIL_NOTFOUND; break;
    case WF_SCENE_FAIL_OTHER:    v.scene = WIFI_SCENE_FAIL_OTHER; break;
    case WF_SCENE_TIMEOUT:       v.scene = WIFI_SCENE_TIMEOUT;    break;
    default:                     return;
    }
    v.ap_ssid = c->ap_ssid;
    v.ap_pass = c->ap_pass;
    v.ssid = c->ssid;
    v.ip = c->ip;
    if (v.scene == WIFI_SCENE_QR || v.scene == WIFI_SCENE_WAIT) {
        render_wifi_text(&v);                    /* bg + texts, QR not yet */
        int64_t t0 = esp_timer_get_time();
        render_wifi_qr(c->ap_ssid, c->ap_pass);  /* 24 band draws, timed   */
        int64_t t1 = esp_timer_get_time();
        if (s_qr_log_pending) {
            s_qr_log_pending = false;
            wf_log_qr_draw(c, (uint32_t)((t1 - t0 + 500) / 1000));
            uint32_t qr_free = h_free();
            wf_log_heap_qr(c, s_ap_heap, s_httpd_heap, qr_free, h_free(), h_min());
        }
    } else {
        render_wifi_text(&v);
    }
}

/* AP SSID from the STA MAC tail: AIPassport-XXXX (uppercase hex, SPEC U2). */
bool wifiset_make_ap_ssid(char out[WF_AP_SSID_MAX + 1])
{
    uint8_t mac[6] = { 0 };
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) != ESP_OK) {
        return false;
    }
    return wf_format_ap_ssid(mac, out);
}
