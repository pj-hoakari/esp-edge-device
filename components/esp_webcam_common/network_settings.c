#include "network_settings.h"
#include "serial_input.h"
#include <stdio.h>
#include <string.h>
#include <stdatomic.h>
#include <stdlib.h>
#include "sdkconfig.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "wifi_auth.h"
#include "mbedtls/base64.h"
#include "network_diagnostics.h"
#include "network_probes.h"
#include "cloud_settings.h"
#include "cloud_settings_values.h"
#include "device_auth.h"
#include "cJSON.h"
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"

static int console_read_byte(unsigned char *c, unsigned timeout)
{
    return usb_serial_jtag_read_bytes(c, 1, timeout);
}

static void console_wait_tx_done(unsigned timeout)
{
    usb_serial_jtag_wait_tx_done(timeout);
}

static void console_driver_install(void)
{
    usb_serial_jtag_driver_config_t config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&config));
    usb_serial_jtag_vfs_use_driver();
}
#else
static int console_read_byte(unsigned char *c, unsigned timeout)
{
    return uart_read_bytes(CONFIG_ESP_CONSOLE_UART_NUM, c, 1, timeout);
}

static void console_wait_tx_done(unsigned timeout)
{
    uart_wait_tx_done(CONFIG_ESP_CONSOLE_UART_NUM, timeout);
}

static void console_driver_install(void)
{
    ESP_ERROR_CHECK(uart_driver_install(CONFIG_ESP_CONSOLE_UART_NUM, 1024, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_set_baudrate(CONFIG_ESP_CONSOLE_UART_NUM, CONFIG_ESP_CONSOLE_UART_BAUDRATE));
}
#endif

static const char *TAG = "network_config";
/* Active settings are immutable after load: HTTP/peer tasks can read without
 * locks. Changes are saved separately and take effect together on reboot. */
static network_settings_t active, saved;
static serial_input_t input;
static atomic_bool uart_logs = true;
typedef struct {
    unsigned char *data;
    size_t size;
    size_t expected;
    unsigned type;
    bool active;
    bool key_password_set;
    char key_password[sizeof(((network_settings_t *)0)->key_password)];
} credential_upload_t;
static credential_upload_t credential_upload;
/* Exact original NVS layout. Never reinterpret a v1 blob as v2. */
typedef struct {
    uint32_t version;
    char ssid[33], password[65], signaling_url[NETWORK_SIGNALING_SIZE];
} network_settings_v1_t;

bool network_settings_uart_logs_enabled(void) { return atomic_load(&uart_logs); }

static void wipe(void *data, size_t size)
{
    volatile unsigned char *p = data;
    while (size--) *p++ = 0;
}

static bool valid_settings(const network_settings_t *s)
{
    if (s->version != NETWORK_SETTINGS_VERSION || !network_eap_valid(s) ||
        !memchr(s->signaling_url, 0, sizeof(s->signaling_url))) return false;
    char url[NETWORK_SIGNALING_SIZE];
    return network_signaling_normalize(s->signaling_url, url, sizeof(url)) && !strcmp(url, s->signaling_url);
}

void network_settings_load(void)
{
    active = (network_settings_t){.version = NETWORK_SETTINGS_VERSION, .enterprise_link = NETWORK_LINK_WPA2};
    if (strlen(CONFIG_WEBCAM_WIFI_SSID) < sizeof(active.ssid) &&
        strlen(CONFIG_WEBCAM_WIFI_PASSWORD) < sizeof(active.password)) {
        strcpy(active.ssid, CONFIG_WEBCAM_WIFI_SSID);
        strcpy(active.password, CONFIG_WEBCAM_WIFI_PASSWORD);
        if (active.ssid[0] && !network_wifi_valid(active.ssid, active.password)) {
            wipe(active.ssid, sizeof(active.ssid));
            wipe(active.password, sizeof(active.password));
            ESP_LOGW(TAG, "Invalid build-time Wi-Fi settings; use serial 'wifi'");
        }
    }
    if (!network_signaling_normalize(CONFIG_WEBCAM_SIGNALING_URL, active.signaling_url,
                                      sizeof(active.signaling_url)))
        ESP_LOGW(TAG, "Invalid build-time signaling URL; use serial 'signaling'");
    nvs_handle_t handle;
    esp_err_t err = nvs_open("network", NVS_READONLY, &handle);
    if (err == ESP_OK) {
        size_t size = 0;
        err = nvs_get_blob(handle, "settings", NULL, &size);
        network_settings_t *stored = calloc(1, sizeof(*stored));
        bool found = false;
        if (stored && err == ESP_OK && size == sizeof(*stored)) {
            err = nvs_get_blob(handle, "settings", stored, &size);
            found = err == ESP_OK && valid_settings(stored);
        } else if (stored && err == ESP_OK && size == sizeof(network_settings_v1_t)) {
            network_settings_v1_t old = {0};
            err = nvs_get_blob(handle, "settings", &old, &size);
            if (err == ESP_OK && old.version == 1 && memchr(old.ssid, 0, sizeof(old.ssid)) &&
                memchr(old.password, 0, sizeof(old.password)) && memchr(old.signaling_url, 0, sizeof(old.signaling_url))) {
                stored->version = NETWORK_SETTINGS_VERSION;
                stored->enterprise_link = NETWORK_LINK_WPA2;
                memcpy(stored->ssid, old.ssid, sizeof(old.ssid));
                memcpy(stored->password, old.password, sizeof(old.password));
                memcpy(stored->signaling_url, old.signaling_url, sizeof(old.signaling_url));
                found = valid_settings(stored);
            }
            wipe(&old, sizeof(old));
        }
        if (found) active = *stored;
        else ESP_LOGW(TAG, "Saved settings unavailable/invalid; using build defaults");
        if (stored) { wipe(stored, sizeof(*stored)); free(stored); }
        nvs_close(handle);
    } else if (err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGW(TAG, "Settings read failed: %s", esp_err_to_name(err));
    }
    saved = active;
}

const network_settings_t *network_settings_active(void) { return &active; }
const network_settings_t *network_settings_saved(void) { return &saved; }

static bool write_settings(const network_settings_t *next)
{
    if (!valid_settings(next)) return false;
    nvs_handle_t handle;
    esp_err_t err = nvs_open("network", NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_set_blob(handle, "settings", next, sizeof(*next));
        if (err == ESP_OK) err = nvs_commit(handle);
        nvs_close(handle);
    }
    if (err == ESP_OK) {
        saved = *next;
        return true;
    }
    ESP_LOGW(TAG, "settings save failed: %s", esp_err_to_name(err));
    return false;
}

bool network_settings_save(const network_settings_t *settings)
{
    return write_settings(settings);
}

static void save_settings(const network_settings_t *next)
{
    if (!valid_settings(next)) { puts("Invalid settings; nothing saved."); return; }
    if (write_settings(next)) puts("Saved. Type reboot to apply all saved settings.");
    else puts("Save failed. Retry before rebooting.");
}

/* echo_mode: 0 = ordinary text, 1 = password mask, 2 = hidden file upload. */
static bool read_line(const char *prompt, char *out, size_t size, unsigned echo_mode)
{
    printf("%s", prompt);
    fflush(stdout);
    for (;;) {
        unsigned char c;
        if (console_read_byte(&c, pdMS_TO_TICKS(100)) != 1) continue;
        bool crlf_tail = input.skip_lf && c == '\n';
        size_t before = input.length;
        serial_result_t result = serial_input_feed(&input, out, size, c);
        /* CRLF's LF belongs to the previous command, not a new user key. */
        if (crlf_tail) continue;
        /* Any key returns from log monitoring to a stable prompt. In
         * particular, Enter alone is enough; no command must be typed blind. */
        if (atomic_exchange(&uart_logs, false)) {
            printf("\nUART logs paused.\n%s", prompt);
            fflush(stdout);
        }
        if (result == SERIAL_MORE) {
            if (echo_mode != 2) {
                if (input.length > before) putchar(echo_mode == 1 ? '*' : c);
                else if (input.length < before) printf("\b \b");
            }
            fflush(stdout);
            continue;
        }
        puts("");
        if (result != SERIAL_READY) {
            wipe(out, size);
            puts(result == SERIAL_CANCEL ? "Cancelled." : "Invalid/overlong input; nothing saved.");
        }
        return result == SERIAL_READY;
    }
}

static void configure_wifi(void)
{
    network_settings_t next = saved;
    next.eap_method = NETWORK_EAP_NONE;
    wipe(next.identity, sizeof(next.identity)); wipe(next.username, sizeof(next.username));
    wipe(next.eap_password, sizeof(next.eap_password)); wipe(next.key_password, sizeof(next.key_password));
    wipe(next.server_domain, sizeof(next.server_domain));
    next.enterprise_link = NETWORK_LINK_WPA2;
    next.server_trust = NETWORK_TRUST_CA;
    next.check_cert_time = 0;
    puts("Wi-Fi setup. Password is masked. Ctrl-C cancels.");
    if (read_line("SSID: ", next.ssid, sizeof(next.ssid), false) &&
        read_line("Password (empty for open network): ", next.password, sizeof(next.password), true)) {
        if (network_wifi_valid(next.ssid, next.password)) save_settings(&next);
        else puts("Invalid Wi-Fi settings: SSID 1-32 bytes; password empty, 8-63 bytes, or 64 hex digits.");
    }
    wipe(&next, sizeof(next));
}

static void list_protocols(void)
{
    puts("wifi: open/WPA2/WPA3 personal (existing PSK setup)");
    for (unsigned i = 1; i < NETWORK_EAP_COUNT; i++)
        printf("eap: %-14s %s\n", network_eap_name(i), wifi_auth_method_available(i) ? "available" : "not in this build");
    puts("PEAP uses inner EAP-MSCHAPv2. TTLS inner methods are selected explicitly.");
    puts("FAST needs ESP_WIFI_MBEDTLS_TLS_CLIENT disabled and an imported binary PAC (no auto provisioning).");
    printf("Enterprise links: wpa, wpa2, wpa3%s, suiteb%s\n",
        wifi_auth_link_available(NETWORK_LINK_WPA3) ? "" : " (not in this build)",
        wifi_auth_link_available(NETWORK_LINK_SUITEB) ? "" : " (not in this build)");
}

static void configure_eap(void)
{
    network_settings_t next = saved;
    char text[40];
    list_protocols();
    if (!read_line("EAP method: ", text, sizeof(text), false)) goto done;
    unsigned method;
    for (method = 1; method < NETWORK_EAP_COUNT; method++) if (!strcmp(text, network_eap_name(method))) break;
    if (!wifi_auth_method_available(method)) { puts("Method unavailable. Type protocols for build requirements."); goto done; }
    next.eap_method = method;
    wipe(next.password, sizeof(next.password));
    wipe(next.identity, sizeof(next.identity)); wipe(next.username, sizeof(next.username));
    wipe(next.eap_password, sizeof(next.eap_password)); wipe(next.key_password, sizeof(next.key_password));
    wipe(next.server_domain, sizeof(next.server_domain));
    next.enterprise_link = NETWORK_LINK_WPA2;
    next.server_trust = NETWORK_TRUST_CA;
    next.check_cert_time = 0;
    if (!read_line("SSID: ", next.ssid, sizeof(next.ssid), false)) goto done;
    if (method != NETWORK_EAP_TLS) {
        if (!read_line("Inner username: ", next.username, sizeof(next.username), false) ||
            !read_line("EAP password: ", next.eap_password, sizeof(next.eap_password), true)) goto done;
    }
    if (!read_line("Outer identity (empty = username): ", next.identity, sizeof(next.identity), false)) goto done;
    if (!next.identity[0]) memcpy(next.identity, next.username, sizeof(next.identity));
    if (method == NETWORK_EAP_TLS &&
        !read_line("Client key password (empty = unencrypted): ", next.key_password, sizeof(next.key_password), true)) goto done;
    if (method != NETWORK_EAP_FAST) {
        if (!read_line("Enterprise link: wpa/wpa2/wpa3/suiteb [wpa2]: ", text, sizeof(text), false)) goto done;
        if (!text[0] || !strcmp(text, "wpa2")) next.enterprise_link = NETWORK_LINK_WPA2;
        else if (!strcmp(text, "wpa")) next.enterprise_link = NETWORK_LINK_WPA;
        else if (!strcmp(text, "wpa3")) next.enterprise_link = NETWORK_LINK_WPA3;
        else if (!strcmp(text, "suiteb")) next.enterprise_link = NETWORK_LINK_SUITEB;
        else { puts("Invalid enterprise link."); goto done; }
        if (!wifi_auth_link_available(next.enterprise_link)) { puts("Link unavailable in this build."); goto done; }
        if (!read_line("Server trust: ca/bundle/none [ca]: ", text, sizeof(text), false)) goto done;
        if (!text[0] || !strcmp(text, "ca")) next.server_trust = NETWORK_TRUST_CA;
        else if (!strcmp(text, "bundle")) next.server_trust = NETWORK_TRUST_BUNDLE;
        else if (!strcmp(text, "none")) { next.server_trust = NETWORK_TRUST_NONE; puts("Server certificate verification disabled for this profile."); }
        else { puts("Invalid trust mode."); goto done; }
        if (next.server_trust != NETWORK_TRUST_NONE &&
            !read_line("Server certificate name (recommended; empty = CA only): ", next.server_domain, sizeof(next.server_domain), false)) goto done;
#ifndef CONFIG_ESP_WIFI_MBEDTLS_TLS_CLIENT
        if (next.server_domain[0] || next.server_trust == NETWORK_TRUST_BUNDLE) {
            puts("Internal TLS does not support server-name matching or the CA bundle. Use a custom CA or rebuild with MbedTLS."); goto done;
        }
#endif
        if (!read_line("Certificate time check: on/off [off; no RTC clock]: ", text, sizeof(text), false)) goto done;
        if (!strcmp(text, "on")) next.check_cert_time = 1;
        else if (text[0] && strcmp(text, "off")) { puts("Invalid time-check option."); goto done; }
    }
    if (!network_eap_valid(&next)) { puts("Invalid EAP profile. TLS needs an identity; other methods need username/password. WPA3 needs server validation; Suite-B needs TLS."); goto done; }
    save_settings(&next);
    puts(method == NETWORK_EAP_FAST ? "Import credential pac before reboot." :
        "Import required credentials before reboot (ca for custom CA; client and key for TLS).");
done:
    wipe(&next, sizeof(next));
}

static void import_credential(unsigned type)
{
    unsigned char *data = calloc(1, WIFI_CREDENTIAL_MAX + 1);
    if (!data) { puts("No credential buffer."); return; }
    char line[129];
    size_t total = 0;
    puts("CREDENTIAL_READY: send base64 in lines <=128 chars; . ends; Ctrl-C cancels. Input is hidden.");
    for (;;) {
        /* 2 means no echo at all, including masks, for machine uploads. */
        if (!read_line("data> ", line, sizeof(line), 2)) goto done;
        if (!strcmp(line, ".")) break;
        unsigned char decoded[96];
        size_t size = 0;
        int ret = mbedtls_base64_decode(decoded, sizeof(decoded), &size, (unsigned char *)line, strlen(line));
        if (ret || !size || total + size > WIFI_CREDENTIAL_MAX) {
            puts("CREDENTIAL_ERROR: invalid base64 or file too large.");
            wipe(decoded, sizeof(decoded));
            goto done;
        }
        memcpy(data + total, decoded, size); total += size;
        wipe(decoded, sizeof(decoded)); wipe(line, sizeof(line));
    }
    if (type != WIFI_CRED_PAC && total && data[total - 1] != 0) {
        if (total == WIFI_CREDENTIAL_MAX) { puts("CREDENTIAL_ERROR: no room for PEM terminator."); goto done; }
        data[total++] = 0;
    }
    esp_err_t err = wifi_credential_save(type, data, total, saved.key_password);
    if (err == ESP_OK) printf("CREDENTIAL_SAVED %s. Reboot to apply.\n", wifi_credential_name(type));
    else printf("CREDENTIAL_ERROR: %s (check PEM/key password/PAC size and NVS space).\n", esp_err_to_name(err));
done:
    wipe(line, sizeof(line)); wipe(data, WIFI_CREDENTIAL_MAX + 1); free(data);
}

static void credential_command(const char *name, bool clear)
{
    for (unsigned type = 0; type < WIFI_CRED_COUNT; type++) if (!strcmp(name, wifi_credential_name(type))) {
        if (clear) printf("Credential clear: %s. Reboot to apply.\n", esp_err_to_name(wifi_credential_clear(type)));
        else import_credential(type);
        return;
    }
    puts("Credential types: ca, client, key, pac.");
}

static void configure_signaling(void)
{
    char text[NETWORK_SIGNALING_SIZE];
    network_settings_t next = saved;
    puts("Enter https://host[:port], or off. HTTP/bare hosts require a development build.");
    if (read_line("Signaling server: ", text, sizeof(text), false)) {
        if (text[0] && network_signaling_normalize(text, next.signaling_url, sizeof(next.signaling_url)))
            save_settings(&next);
        else puts("Invalid or disallowed server. Use an HTTPS origin with no path, credentials or query; use off to disable.");
    }
    wipe(&next, sizeof(next));
}

static void configure_cloud(void)
{
    cloud_settings_t next = *cloud_settings_saved();
    char edge[CLOUD_EDGE_ID_SIZE];
    char idp[CLOUD_IDP_URL_SIZE];
    char project[CLOUD_PROJECT_SIZE];
    char key[CLOUD_API_KEY_SIZE];
    char firestore[CLOUD_HOST_SIZE];
    char auth[CLOUD_HOST_SIZE];
    puts("Cloud signaling setup. The Edge Bridge URL is set by the signaling command.");
    puts("Ctrl-C cancels. Device authorization obtains event_access automatically.");
    if (!read_line("Edge device ID (16 lowercase hex): ", edge, sizeof(edge), false)) goto done;
    if (!read_line("IdP issuer (https://host[:port], no path): ", idp, sizeof(idp), false)) goto done;
    if (!read_line("Firebase project ID: ", project, sizeof(project), false)) goto done;
    if (!read_line("Firebase Web API key: ", key, sizeof(key), false)) goto done;
    if (!read_line("Firestore emulator (https://host[:port]; empty = production): ", firestore, sizeof(firestore), false)) goto done;
    if (!read_line("Auth emulator (https://host[:port]; empty = production): ", auth, sizeof(auth), false)) goto done;
    snprintf(next.idp_url, sizeof(next.idp_url), "%s", idp);
    snprintf(next.edge_device_id, sizeof(next.edge_device_id), "%s", edge);
    snprintf(next.firebase_project_id, sizeof(next.firebase_project_id), "%s", project);
    snprintf(next.firebase_api_key, sizeof(next.firebase_api_key), "%s", key);
    snprintf(next.firestore_emulator_host, sizeof(next.firestore_emulator_host), "%s", firestore);
    snprintf(next.auth_emulator_host, sizeof(next.auth_emulator_host), "%s", auth);
    if (!next.idp_url[0] || !cloud_idp_url_valid(next.idp_url) || !cloud_settings_valid(&next)) {
        puts("Invalid cloud settings. Edge ID must be 16 lowercase hex; IdP must be an HTTP(S) origin; project/API key are required; hosts are host[:port] or empty.");
    } else if (cloud_settings_save_config(&next)) {
        puts("Cloud settings saved. Reboot to start device authorization.");
    } else {
        puts("Cloud settings save failed.");
    }
done:
    wipe(edge, sizeof(edge)); wipe(idp, sizeof(idp)); wipe(project, sizeof(project)); wipe(key, sizeof(key));
    wipe(firestore, sizeof(firestore)); wipe(auth, sizeof(auth));
    wipe(&next, sizeof(next));
}

static void configure_cloud_token(void)
{
    cloud_settings_t next = *cloud_settings_saved();
    char *token = calloc(1, CLOUD_TOKEN_SIZE);
    if (!token) { puts("No token buffer."); return; }
    puts("Paste the event_access JWT. It is masked. Ctrl-C cancels.");
    if (!read_line("event_access: ", token, CLOUD_TOKEN_SIZE, true)) goto done;
    if (!cloud_settings_apply_token(&next, token)) {
        puts("Invalid event_access token: expected a JWT with tenant_id, event_id, exp and token_use=event_access.");
        goto done;
    }
    if (!cloud_settings_save(&next)) {
        puts("Token parsed but not saved. Run cloud first and check the profile.");
        goto done;
    }
    printf("Token saved: tenant=%s event=%s expires=%lld. Type reboot to apply.\n",
           next.tenant_id, next.event_id, (long long)next.event_access_expires_at);
done:
    wipe(token, CLOUD_TOKEN_SIZE); free(token);
    wipe(&next, sizeof(next));
}

static bool json_field(const cJSON *root, const char *name, char *out, size_t size)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, name);
    if (!cJSON_IsString(item) || !item->valuestring) return false;
    if (strlen(item->valuestring) >= size) return false;
    memcpy(out, item->valuestring, strlen(item->valuestring) + 1);
    return true;
}

static void json_print(cJSON *root)
{
    if (!root) return;
    char *line = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!line) return;
    printf("%s\n", line);
    fflush(stdout);
    cJSON_free(line);
}

static void json_error(const char *message)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) return;
    cJSON_AddStringToObject(root, "type", "error");
    cJSON_AddStringToObject(root, "error", message);
    json_print(root);
}

static void json_config_result(bool ok, const char *error)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) return;
    cJSON_AddStringToObject(root, "type", "config_result");
    cJSON_AddBoolToObject(root, "ok", ok);
    if (!ok && error) cJSON_AddStringToObject(root, "error", error);
    json_print(root);
}

static void json_credential_result(bool ok, const char *error)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) return;
    cJSON_AddStringToObject(root, "type", "credential_result");
    cJSON_AddBoolToObject(root, "ok", ok);
    if (!ok && error) cJSON_AddStringToObject(root, "error", error);
    json_print(root);
}

static bool json_bool_field(const cJSON *root, const char *name, bool *out)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, name);
    if (!cJSON_IsBool(item)) return false;
    *out = cJSON_IsTrue(item);
    return true;
}

static int eap_method_index(const char *name)
{
    for (unsigned method = 0; method < NETWORK_EAP_COUNT; method++)
        if (!strcmp(name, network_eap_name(method))) return (int)method;
    return -1;
}

static int enterprise_link_index(const char *name)
{
    static const char *const names[] = {"wpa", "wpa2", "wpa3", "suiteb"};
    for (unsigned link = 0; link <= NETWORK_LINK_SUITEB; link++)
        if (!strcmp(name, names[link])) return (int)link;
    return -1;
}

static int server_trust_index(const char *name)
{
    static const char *const names[] = {"ca", "bundle", "none"};
    for (unsigned trust = 0; trust <= NETWORK_TRUST_NONE; trust++)
        if (!strcmp(name, names[trust])) return (int)trust;
    return -1;
}

static int credential_kind_index(const char *name)
{
    for (unsigned kind = 0; kind < WIFI_CRED_COUNT; kind++)
        if (!strcmp(name, wifi_credential_name(kind))) return (int)kind;
    return -1;
}

static bool credential_present(unsigned kind)
{
    size_t size = 0;
    return wifi_credential_size(kind, &size) == ESP_OK && size > 0;
}

static void credential_upload_reset(bool wipe_buffer)
{
    if (credential_upload.data) {
        if (wipe_buffer) wipe(credential_upload.data, WIFI_CREDENTIAL_MAX + 1);
        free(credential_upload.data);
        credential_upload.data = NULL;
    }
    credential_upload.size = 0;
    credential_upload.expected = 0;
    credential_upload.type = 0;
    credential_upload.active = false;
    credential_upload.key_password_set = false;
    wipe(credential_upload.key_password, sizeof(credential_upload.key_password));
}

static const char *credential_save_error(esp_err_t err)
{
    if (err == ESP_ERR_INVALID_ARG) return "invalid_credential";
    if (err == ESP_ERR_INVALID_SIZE) return "pac_too_small";
    return "save_failed";
}

static void reboot_after_config(void)
{
    vTaskDelay(pdMS_TO_TICKS(500));
    fflush(stdout);
    console_wait_tx_done(pdMS_TO_TICKS(500));
    esp_restart();
}

static void json_config_v1(const cJSON *root)
{
    char ssid[sizeof(((network_settings_t *)0)->ssid)];
    char password[sizeof(((network_settings_t *)0)->password)];
    char signaling[NETWORK_SIGNALING_SIZE];
    char idp[CLOUD_IDP_URL_SIZE];
    char project[CLOUD_PROJECT_SIZE];
    char key[CLOUD_API_KEY_SIZE];
    char firestore[CLOUD_HOST_SIZE];
    char auth[CLOUD_HOST_SIZE];
    char edge[CLOUD_EDGE_ID_SIZE];
    bool fields = json_field(root, "wifi_ssid", ssid, sizeof(ssid)) &&
        json_field(root, "wifi_password", password, sizeof(password)) &&
        json_field(root, "signaling_url", signaling, sizeof(signaling)) &&
        json_field(root, "idp_url", idp, sizeof(idp)) &&
        json_field(root, "firebase_project_id", project, sizeof(project)) &&
        json_field(root, "firebase_api_key", key, sizeof(key)) &&
        json_field(root, "firestore_emulator_host", firestore, sizeof(firestore)) &&
        json_field(root, "firebase_auth_emulator_host", auth, sizeof(auth)) &&
        json_field(root, "edge_device_id", edge, sizeof(edge));
    if (!fields) {
        wipe(ssid, sizeof(ssid)); wipe(password, sizeof(password));
        wipe(signaling, sizeof(signaling)); wipe(idp, sizeof(idp));
        wipe(project, sizeof(project)); wipe(key, sizeof(key));
        wipe(firestore, sizeof(firestore)); wipe(auth, sizeof(auth));
        wipe(edge, sizeof(edge));
        json_config_result(false, "missing_or_invalid_field");
        return;
    }

    if (!network_wifi_valid(ssid, password)) {
        wipe(ssid, sizeof(ssid)); wipe(password, sizeof(password));
        wipe(signaling, sizeof(signaling)); wipe(idp, sizeof(idp));
        wipe(project, sizeof(project)); wipe(key, sizeof(key));
        wipe(firestore, sizeof(firestore)); wipe(auth, sizeof(auth));
        wipe(edge, sizeof(edge));
        json_config_result(false, "invalid_wifi");
        return;
    }

    network_settings_t net = {
        .version = NETWORK_SETTINGS_VERSION,
        .enterprise_link = NETWORK_LINK_WPA2,
        .server_trust = NETWORK_TRUST_CA,
    };
    snprintf(net.ssid, sizeof(net.ssid), "%s", ssid);
    snprintf(net.password, sizeof(net.password), "%s", password);
    bool signaling_ok = signaling[0] &&
        network_signaling_normalize(signaling, net.signaling_url, sizeof(net.signaling_url));
    cloud_settings_t cloud = *cloud_settings_active();
    cloud.version = CLOUD_SETTINGS_VERSION;
    snprintf(cloud.edge_device_id, sizeof(cloud.edge_device_id), "%s", edge);
    snprintf(cloud.firebase_project_id, sizeof(cloud.firebase_project_id), "%s", project);
    snprintf(cloud.firebase_api_key, sizeof(cloud.firebase_api_key), "%s", key);
    snprintf(cloud.firestore_emulator_host, sizeof(cloud.firestore_emulator_host), "%s", firestore);
    snprintf(cloud.auth_emulator_host, sizeof(cloud.auth_emulator_host), "%s", auth);
    snprintf(cloud.idp_url, sizeof(cloud.idp_url), "%s", idp);
    bool cloud_ok = idp[0] && cloud_idp_url_valid(idp) && cloud_settings_valid(&cloud);

    bool ok = false;
    network_settings_t previous_net = *network_settings_saved();
    if (!signaling_ok) {
        json_config_result(false, "invalid_signaling_url");
    } else if (!cloud_ok) {
        json_config_result(false, "invalid_cloud_settings");
    } else if (!network_settings_save(&net)) {
        json_config_result(false, "save_failed");
    } else if (!cloud_settings_save_config(&cloud)) {
        /* Best-effort rollback; a power loss between the two commits is still
         * possible because NVS has no cross-namespace transaction. */
        network_settings_save(&previous_net);
        json_config_result(false, "save_failed");
    } else {
        json_config_result(true, NULL);
        ok = true;
    }

    wipe(ssid, sizeof(ssid)); wipe(password, sizeof(password));
    wipe(signaling, sizeof(signaling)); wipe(idp, sizeof(idp));
    wipe(project, sizeof(project)); wipe(key, sizeof(key));
    wipe(firestore, sizeof(firestore)); wipe(auth, sizeof(auth));
    wipe(edge, sizeof(edge));
    wipe(&net, sizeof(net));
    wipe(&cloud, sizeof(cloud));
    if (ok) reboot_after_config();
}

static void json_capabilities(void)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) return;
    cJSON_AddStringToObject(root, "type", "capabilities");
    cJSON *methods = cJSON_AddArrayToObject(root, "eap_methods");
    for (unsigned method = 1; method < NETWORK_EAP_COUNT; method++)
        if (wifi_auth_method_available(method))
            cJSON_AddItemToArray(methods, cJSON_CreateString(network_eap_name(method)));
    static const char *const link_names[] = {"wpa", "wpa2", "wpa3", "suiteb"};
    cJSON *links = cJSON_AddArrayToObject(root, "links");
    for (unsigned link = 0; link <= NETWORK_LINK_SUITEB; link++)
        if (wifi_auth_link_available(link))
            cJSON_AddItemToArray(links, cJSON_CreateString(link_names[link]));
    cJSON *trusts = cJSON_AddArrayToObject(root, "trusts");
    cJSON_AddItemToArray(trusts, cJSON_CreateString("ca"));
#ifdef CONFIG_ESP_WIFI_MBEDTLS_TLS_CLIENT
    cJSON_AddItemToArray(trusts, cJSON_CreateString("bundle"));
    cJSON_AddBoolToObject(root, "server_name", true);
#else
    cJSON_AddBoolToObject(root, "server_name", false);
#endif
    cJSON_AddItemToArray(trusts, cJSON_CreateString("none"));
    cJSON_AddNumberToObject(root, "credential_pem_max", WIFI_CREDENTIAL_MAX - 1);
    cJSON_AddNumberToObject(root, "credential_pac_min", 512);
    cJSON_AddNumberToObject(root, "credential_pac_max", WIFI_CREDENTIAL_MAX);
    cJSON_AddNumberToObject(root, "credential_chunk_max", 512);
    json_print(root);
}

static void json_config_v2(const cJSON *root)
{
    struct {
        char ssid[sizeof(((network_settings_t *)0)->ssid)];
        char password[sizeof(((network_settings_t *)0)->password)];
        char eap_method[16];
        char identity[sizeof(((network_settings_t *)0)->identity)];
        char username[sizeof(((network_settings_t *)0)->username)];
        char eap_password[sizeof(((network_settings_t *)0)->eap_password)];
        char key_password[sizeof(((network_settings_t *)0)->key_password)];
        char enterprise_link[16];
        char server_trust[16];
        char server_domain[sizeof(((network_settings_t *)0)->server_domain)];
        char signaling[NETWORK_SIGNALING_SIZE];
        char idp[CLOUD_IDP_URL_SIZE];
        char project[CLOUD_PROJECT_SIZE];
        char key[CLOUD_API_KEY_SIZE];
        char firestore[CLOUD_HOST_SIZE];
        char auth[CLOUD_HOST_SIZE];
        char edge[CLOUD_EDGE_ID_SIZE];
        bool check_cert_time;
    } f = {0};
    bool fields = json_field(root, "wifi_ssid", f.ssid, sizeof(f.ssid)) &&
        json_field(root, "wifi_password", f.password, sizeof(f.password)) &&
        json_field(root, "eap_method", f.eap_method, sizeof(f.eap_method)) &&
        json_field(root, "identity", f.identity, sizeof(f.identity)) &&
        json_field(root, "username", f.username, sizeof(f.username)) &&
        json_field(root, "eap_password", f.eap_password, sizeof(f.eap_password)) &&
        json_field(root, "key_password", f.key_password, sizeof(f.key_password)) &&
        json_field(root, "enterprise_link", f.enterprise_link, sizeof(f.enterprise_link)) &&
        json_field(root, "server_trust", f.server_trust, sizeof(f.server_trust)) &&
        json_field(root, "server_domain", f.server_domain, sizeof(f.server_domain)) &&
        json_field(root, "signaling_url", f.signaling, sizeof(f.signaling)) &&
        json_field(root, "idp_url", f.idp, sizeof(f.idp)) &&
        json_field(root, "firebase_project_id", f.project, sizeof(f.project)) &&
        json_field(root, "firebase_api_key", f.key, sizeof(f.key)) &&
        json_field(root, "firestore_emulator_host", f.firestore, sizeof(f.firestore)) &&
        json_field(root, "firebase_auth_emulator_host", f.auth, sizeof(f.auth)) &&
        json_field(root, "edge_device_id", f.edge, sizeof(f.edge)) &&
        json_bool_field(root, "check_cert_time", &f.check_cert_time);
    if (!fields) {
        wipe(&f, sizeof(f));
        json_config_result(false, "missing_or_invalid_field");
        return;
    }

    int method = eap_method_index(f.eap_method);
    int link = enterprise_link_index(f.enterprise_link);
    int trust = server_trust_index(f.server_trust);
    if (method < 0 || link < 0 || trust < 0) {
        wipe(&f, sizeof(f));
        json_config_result(false, "invalid_eap");
        return;
    }

    network_settings_t net = {
        .version = NETWORK_SETTINGS_VERSION,
        .eap_method = (unsigned)method,
        .enterprise_link = (unsigned)link,
        .server_trust = (unsigned)trust,
        .check_cert_time = f.check_cert_time ? 1 : 0,
    };
    snprintf(net.ssid, sizeof(net.ssid), "%s", f.ssid);
    if (net.eap_method == NETWORK_EAP_NONE) {
        snprintf(net.password, sizeof(net.password), "%s", f.password);
    } else {
        snprintf(net.identity, sizeof(net.identity), "%s", f.identity);
        snprintf(net.username, sizeof(net.username), "%s", f.username);
        snprintf(net.eap_password, sizeof(net.eap_password), "%s", f.eap_password);
        snprintf(net.key_password, sizeof(net.key_password), "%s", f.key_password);
        snprintf(net.server_domain, sizeof(net.server_domain), "%s", f.server_domain);
        if (!net.identity[0] && net.username[0])
            snprintf(net.identity, sizeof(net.identity), "%s", net.username);
    }

    if (!network_eap_valid(&net)) {
        wipe(&net, sizeof(net)); wipe(&f, sizeof(f));
        json_config_result(false, "invalid_eap");
        return;
    }
    if (!wifi_auth_method_available(net.eap_method)) {
        wipe(&net, sizeof(net)); wipe(&f, sizeof(f));
        json_config_result(false, "unsupported_eap_method");
        return;
    }
    if (!wifi_auth_link_available(net.enterprise_link)) {
        wipe(&net, sizeof(net)); wipe(&f, sizeof(f));
        json_config_result(false, "unsupported_enterprise_link");
        return;
    }
#ifndef CONFIG_ESP_WIFI_MBEDTLS_TLS_CLIENT
    if (net.server_trust == NETWORK_TRUST_BUNDLE) {
        wipe(&net, sizeof(net)); wipe(&f, sizeof(f));
        json_config_result(false, "unsupported_trust");
        return;
    }
    if (net.server_domain[0]) {
        wipe(&net, sizeof(net)); wipe(&f, sizeof(f));
        json_config_result(false, "unsupported_server_name");
        return;
    }
#endif
    if (net.eap_method != NETWORK_EAP_NONE) {
        if (net.server_trust == NETWORK_TRUST_CA &&
            net.eap_method != NETWORK_EAP_FAST && !credential_present(WIFI_CRED_CA)) {
            wipe(&net, sizeof(net)); wipe(&f, sizeof(f));
            json_config_result(false, "missing_credential");
            return;
        }
        if (net.eap_method == NETWORK_EAP_TLS) {
            if (!credential_present(WIFI_CRED_CLIENT) || !credential_present(WIFI_CRED_KEY)) {
                wipe(&net, sizeof(net)); wipe(&f, sizeof(f));
                json_config_result(false, "missing_credential");
                return;
            }
            if (wifi_auth_validate_key_password(net.key_password) != ESP_OK) {
                wipe(&net, sizeof(net)); wipe(&f, sizeof(f));
                json_config_result(false, "invalid_key_password");
                return;
            }
        }
        if (net.eap_method == NETWORK_EAP_FAST && !credential_present(WIFI_CRED_PAC)) {
            wipe(&net, sizeof(net)); wipe(&f, sizeof(f));
            json_config_result(false, "missing_credential");
            return;
        }
    }

    bool signaling_ok = f.signaling[0] &&
        network_signaling_normalize(f.signaling, net.signaling_url, sizeof(net.signaling_url));
    cloud_settings_t cloud = *cloud_settings_active();
    cloud.version = CLOUD_SETTINGS_VERSION;
    snprintf(cloud.edge_device_id, sizeof(cloud.edge_device_id), "%s", f.edge);
    snprintf(cloud.firebase_project_id, sizeof(cloud.firebase_project_id), "%s", f.project);
    snprintf(cloud.firebase_api_key, sizeof(cloud.firebase_api_key), "%s", f.key);
    snprintf(cloud.firestore_emulator_host, sizeof(cloud.firestore_emulator_host), "%s", f.firestore);
    snprintf(cloud.auth_emulator_host, sizeof(cloud.auth_emulator_host), "%s", f.auth);
    snprintf(cloud.idp_url, sizeof(cloud.idp_url), "%s", f.idp);
    bool cloud_ok = f.idp[0] && cloud_idp_url_valid(f.idp) && cloud_settings_valid(&cloud);

    network_settings_t previous_net = *network_settings_saved();
    if (!signaling_ok) {
        json_config_result(false, "invalid_signaling_url");
    } else if (!cloud_ok) {
        json_config_result(false, "invalid_cloud_settings");
    } else if (!network_settings_save(&net)) {
        json_config_result(false, "save_failed");
    } else if (!cloud_settings_save_config(&cloud)) {
        network_settings_save(&previous_net);
        json_config_result(false, "save_failed");
    } else {
        json_config_result(true, NULL);
    }

    wipe(&net, sizeof(net));
    wipe(&cloud, sizeof(cloud));
    wipe(&f, sizeof(f));
}

static void json_config(const cJSON *root)
{
    const cJSON *version = cJSON_GetObjectItemCaseSensitive(root, "version");
    if (!cJSON_IsNumber(version)) {
        json_config_result(false, "unsupported_version");
        return;
    }
    if (version->valueint == 1) json_config_v1(root);
    else if (version->valueint == 2) json_config_v2(root);
    else json_config_result(false, "unsupported_version");
}

static void json_credential_begin(const cJSON *root)
{
    const cJSON *kind = cJSON_GetObjectItemCaseSensitive(root, "kind");
    if (!cJSON_IsString(kind) || !kind->valuestring) {
        json_credential_result(false, "invalid_kind");
        return;
    }
    int type = credential_kind_index(kind->valuestring);
    if (type < 0) {
        json_credential_result(false, "invalid_kind");
        return;
    }
    const cJSON *size = cJSON_GetObjectItemCaseSensitive(root, "size");
    if (!cJSON_IsNumber(size) || size->valuedouble < 1 ||
        size->valuedouble > WIFI_CREDENTIAL_MAX ||
        size->valuedouble != (double)(size_t)size->valuedouble) {
        json_credential_result(false, "invalid_credential");
        return;
    }
    size_t expected = (size_t)size->valuedouble;
    if (type == WIFI_CRED_PAC) {
        if (expected < 512) {
            json_credential_result(false, "pac_too_small");
            return;
        }
    } else if (expected > WIFI_CREDENTIAL_MAX - 1) {
        json_credential_result(false, "too_large");
        return;
    }
    credential_upload_reset(true);
    unsigned char *data = calloc(1, WIFI_CREDENTIAL_MAX + 1);
    if (!data) {
        json_credential_result(false, "save_failed");
        return;
    }
    credential_upload.data = data;
    credential_upload.expected = expected;
    credential_upload.type = (unsigned)type;
    credential_upload.active = true;
    if (type == WIFI_CRED_KEY) {
        const cJSON *password = cJSON_GetObjectItemCaseSensitive(root, "key_password");
        if (password) {
            if (!cJSON_IsString(password) || !password->valuestring ||
                strlen(password->valuestring) >= sizeof(credential_upload.key_password)) {
                credential_upload_reset(true);
                json_credential_result(false, "invalid_credential");
                return;
            }
            snprintf(credential_upload.key_password,
                sizeof(credential_upload.key_password), "%s", password->valuestring);
            credential_upload.key_password_set = true;
        }
    }
    json_credential_result(true, NULL);
}

static void json_credential_chunk(const cJSON *root)
{
    if (!credential_upload.active) {
        json_credential_result(false, "no_upload");
        return;
    }
    const cJSON *data = cJSON_GetObjectItemCaseSensitive(root, "data");
    if (!cJSON_IsString(data) || !data->valuestring) {
        json_credential_result(false, "invalid_base64");
        return;
    }
    unsigned char decoded[512];
    size_t decoded_size = 0;
    int ret = mbedtls_base64_decode(decoded, sizeof(decoded), &decoded_size,
        (const unsigned char *)data->valuestring, strlen(data->valuestring));
    if (ret != 0 || decoded_size == 0) {
        wipe(decoded, sizeof(decoded));
        json_credential_result(false, "invalid_base64");
        return;
    }
    if (decoded_size > credential_upload.expected - credential_upload.size) {
        wipe(decoded, sizeof(decoded));
        json_credential_result(false, "too_large");
        return;
    }
    memcpy(credential_upload.data + credential_upload.size, decoded, decoded_size);
    credential_upload.size += decoded_size;
    wipe(decoded, sizeof(decoded));
    json_credential_result(true, NULL);
}

static void json_credential_end(void)
{
    if (!credential_upload.active) {
        json_credential_result(false, "no_upload");
        return;
    }
    if (credential_upload.size != credential_upload.expected) {
        credential_upload_reset(true);
        json_credential_result(false, "wrong_size");
        return;
    }
    if (credential_upload.type != WIFI_CRED_PAC) {
        if (credential_upload.size && credential_upload.data[credential_upload.size - 1] == 0) {
            /* Already NUL-terminated. */
        } else if (credential_upload.size < WIFI_CREDENTIAL_MAX) {
            credential_upload.data[credential_upload.size++] = 0;
        } else {
            credential_upload_reset(true);
            json_credential_result(false, "too_large");
            return;
        }
    }
    const char *password = NULL;
    if (credential_upload.type == WIFI_CRED_KEY) {
        password = credential_upload.key_password_set
            ? credential_upload.key_password : saved.key_password;
    }
    esp_err_t err = wifi_credential_save(credential_upload.type,
        credential_upload.data, credential_upload.size, password);
    if (err == ESP_OK) {
        credential_upload_reset(true);
        json_credential_result(true, NULL);
    } else {
        const char *error = credential_save_error(err);
        credential_upload_reset(true);
        json_credential_result(false, error);
    }
}

static void json_credential_abort(void)
{
    credential_upload_reset(true);
    json_credential_result(true, NULL);
}

static void json_status(void)
{
    const cloud_settings_t *cloud = cloud_settings_active();
    cJSON *root = cJSON_CreateObject();
    if (!root) return;
    cJSON_AddStringToObject(root, "type", "status");
    cJSON_AddBoolToObject(root, "configured", cloud_settings_configured());
    cJSON_AddStringToObject(root, "edge_device_id", cloud->edge_device_id);
    cJSON_AddStringToObject(root, "authorization", cloud_authorization_name(cloud));
    json_print(root);
}

static void handle_json_command(const char *line)
{
    cJSON *root = cJSON_ParseWithOpts(line, NULL, true);
    if (!root) {
        json_error("invalid_json");
        return;
    }
    const cJSON *type = cJSON_GetObjectItemCaseSensitive(root, "type");
    if (!cJSON_IsString(type) || !type->valuestring) {
        cJSON_Delete(root);
        json_error("missing_type");
        return;
    }
    if (!strcmp(type->valuestring, "config")) {
        json_config(root);
    } else if (!strcmp(type->valuestring, "capabilities")) {
        json_capabilities();
    } else if (!strcmp(type->valuestring, "credential_begin")) {
        json_credential_begin(root);
    } else if (!strcmp(type->valuestring, "credential_chunk")) {
        json_credential_chunk(root);
    } else if (!strcmp(type->valuestring, "credential_end")) {
        json_credential_end();
    } else if (!strcmp(type->valuestring, "credential_abort")) {
        json_credential_abort();
    } else if (!strcmp(type->valuestring, "status")) {
        json_status();
    } else if (!strcmp(type->valuestring, "device_authorization")) {
        if (!device_auth_request_start()) json_error("authorization_queue_full_or_unavailable");
    } else if (!strcmp(type->valuestring, "reboot")) {
        credential_upload_reset(true);
        cJSON *reply = cJSON_CreateObject();
        cJSON_AddStringToObject(reply, "type", "reboot");
        cJSON_AddBoolToObject(reply, "ok", true);
        json_print(reply);
        reboot_after_config();
    } else {
        json_error("unknown_command");
    }
    cJSON_Delete(root);
}

static bool read_command_line(const char *prompt, char *out, size_t size)
{
    bool started = false;
    bool silent = false;
    for (;;) {
        unsigned char c;
        if (console_read_byte(&c, pdMS_TO_TICKS(100)) != 1)
            continue;
        bool crlf_tail = input.skip_lf && c == '\n';
        if (!started) {
            started = true;
            silent = c == '{';
            bool was_logging = atomic_exchange(&uart_logs, false);
            if (!silent) {
                if (was_logging) printf("\nUART logs paused.\n");
                printf("%s", prompt);
                fflush(stdout);
            }
        }
        size_t before = input.length;
        serial_result_t result = serial_input_feed(&input, out, size, c);
        if (crlf_tail) continue;
        if (result == SERIAL_MORE) {
            if (!silent) {
                if (input.length > before) putchar(c);
                else if (input.length < before) printf("\b \b");
                fflush(stdout);
            }
            continue;
        }
        if (!silent) puts("");
        if (result != SERIAL_READY) {
            wipe(out, size);
            if (silent) json_error(result == SERIAL_CANCEL ? "cancelled" : "invalid_json");
            else puts(result == SERIAL_CANCEL ? "Cancelled." : "Invalid/overlong input; nothing saved.");
        }
        return result == SERIAL_READY;
    }
}

static void show_settings(const char *label, const network_settings_t *s)
{
    printf("%s\n  SSID: %s\n  Password: %s\n  Signaling: %s\n", label,
        s->ssid[0] ? s->ssid : "(not configured)", s->password[0] ? "(set, hidden)" : "(empty)",
        s->signaling_url[0] ? s->signaling_url : "(disabled)");
    printf("  Authentication: %s\n", network_eap_name(s->eap_method));
    if (s->eap_method) {
        static const char *const links[] = {"wpa", "wpa2", "wpa3", "suiteb"};
        static const char *const trust[] = {"custom CA", "system CA bundle", "no verification"};
        printf("  Identity: %s\n  Username: %s\n  EAP password: %s\n  Key password: %s\n"
            "  Link: %s\n  Trust: %s\n  Server name: %s\n  Certificate time check: %s\n",
            s->identity, s->username, s->eap_password[0] ? "(set, hidden)" : "(empty)",
            s->key_password[0] ? "(set, hidden)" : "(empty)", links[s->enterprise_link], trust[s->server_trust],
            s->server_domain[0] ? s->server_domain : "(not set)", s->check_cert_time ? "on" : "off");
    }
}

static void console_task(void *arg)
{
    puts("\nNetwork setup ready. Commands: help, show, ping [IPv4], check signaling/stun, wifi, eap, protocols, credentials, clock, signaling, cloud, token, reboot, logs on/off. JSON Lines: config/status/capabilities/credential_begin/credential_chunk/credential_end/credential_abort/device_authorization/reboot.");
    puts("UART logs paused. Disable terminal local echo. Password is masked.");
    puts("Use logs on to monitor; press Enter to pause logs and return to setup.");
    for (;;) {
        char command[4096];
        if (!read_command_line("\nesp> ", command, sizeof(command))) continue;
        if (command[0] == '{') { handle_json_command(command); wipe(command, sizeof(command)); continue; }
        if (!strcmp(command, "wifi")) configure_wifi();
        else if (!strcmp(command, "eap")) configure_eap();
        else if (!strcmp(command, "protocols")) list_protocols();
        else if (!strcmp(command, "clock")) {
            char text[24], *end;
            if (read_line("Current UTC Unix seconds (2020-2100): ", text, sizeof(text), false)) {
                long long value = strtoll(text, &end, 10);
                if (!text[0] || *end || wifi_auth_set_time(value) != ESP_OK) puts("Invalid time.");
                else puts("System time set for this boot. Pending EAP retries use this clock.");
            }
        }
        else if (!strncmp(command, "credential ", 11)) credential_command(command + 11, false);
        else if (!strncmp(command, "credential-clear ", 17)) credential_command(command + 17, true);
        else if (!strcmp(command, "credentials")) {
            for (unsigned type = 0; type < WIFI_CRED_COUNT; type++) {
                size_t size = 0;
                esp_err_t err = wifi_credential_size(type, &size);
                printf("%s: %s (%u bytes)\n", wifi_credential_name(type), err == ESP_OK ? "stored" : "not available", (unsigned)size);
            }
            puts("Import: credential ca/client/key/pac. Clear: credential-clear ca/client/key/pac.");
        }
        else if (!strcmp(command, "signaling")) configure_signaling();
        else if (!strcmp(command, "cloud")) configure_cloud();
        else if (!strcmp(command, "token")) configure_cloud_token();
        else if (!strcmp(command, "ping")) network_diagnostics_ping("");
        else if (!strncmp(command, "ping ", 5)) network_diagnostics_ping(command + 5);
        else if (!strcmp(command, "check signaling")) network_probes_signaling();
        else if (!strcmp(command, "check stun")) network_probes_stun();
        else if (!strcmp(command, "check")) puts("Usage: check signaling | check stun (connectivity only)");
        else if (!strcmp(command, "show")) {
            network_diagnostics_show();
            show_settings("Active (this boot):", &active);
            show_settings("Saved (next boot):", &saved);
            cloud_settings_show("Cloud active (this boot):", cloud_settings_active());
            cloud_settings_show("Cloud saved (next boot):", cloud_settings_saved());
        } else if (!strcmp(command, "logs on")) {
            puts("UART logs enabled. Press Enter to pause and return to setup.");
            fflush(stdout);
            atomic_store(&uart_logs, true);
        } else if (!strcmp(command, "logs off")) {
            puts("UART logs paused.");
        } else if (!strcmp(command, "reboot")) {
            puts("Restarting with saved settings...");
            fflush(stdout);
            console_wait_tx_done(pdMS_TO_TICKS(500));
            esp_restart();
        } else if (command[0]) puts("Commands: help, show, ping [IPv4], check signaling/stun, wifi, eap, protocols, credentials, clock, signaling, cloud, token, reboot, logs on/off. Settings apply on reboot.");
        wipe(command, sizeof(command));
    }
}

void network_settings_console_start(void)
{
    console_driver_install();
    atomic_store(&uart_logs, false);
    if (xTaskCreate(console_task, "net_console", 16384, NULL, 2, NULL) != pdPASS)
        ESP_ERROR_CHECK(ESP_ERR_NO_MEM);
}
