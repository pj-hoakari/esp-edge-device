#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../../components/esp_webcam_common/cloud_signaling.c"

#define EVENT_ACCESS_SECRET "event-access-secret-8c1d"
#define CUSTOM_TOKEN_SECRET "custom-token-secret-3b2e"
#define OLD_ID_TOKEN_SECRET "old-id-token-secret-6a4f"
#define SIGNIN_ID_TOKEN_SECRET "signin-id-token-secret-1d7c"
#define REFRESHED_ID_TOKEN_SECRET "refreshed-id-token-secret-5e9a"
#define REFRESH_TOKEN_SECRET "refresh-token-secret-2f8b"

typedef enum {
    CALL_ENSURE_ACCESS,
    CALL_FORCE_REFRESH,
    CALL_ISSUE_TOKEN,
    CALL_SIGN_IN,
    CALL_REFRESH,
    CALL_FIRESTORE_LIST,
    CALL_FIRESTORE_BATCH,
} fake_call_t;

#define CALL_MAX 32
#define LIST_RECORD_MAX 8
#define BATCH_BODY_MAX 8192
#define LIST_BODY_MAX 4096

static fake_call_t recorded_calls[CALL_MAX];
static size_t recorded_call_count;
static char log_text[16384];
static size_t log_length;

static bool ensure_access_result;
static bool force_refresh_result;
static int issue_status;
static int issue_count;
static char issue_event_access[CLOUD_TOKEN_SIZE];
static int sign_in_count;
static char sign_in_custom_token[FIREBASE_TOKEN_SIZE];
static int refresh_count;
static bool refresh_result;
static int list_failures;
static int list_fail_status;
static int list_count;
static char list_paths[LIST_RECORD_MAX][320];
static char list_queries[LIST_RECORD_MAX][64];
static char list_id_tokens[LIST_RECORD_MAX][FIREBASE_TOKEN_SIZE];
static char list_bodies[LIST_RECORD_MAX][LIST_BODY_MAX];
static int list_body_count;
static int list_body_read_index;
static int batch_failures;
static int batch_fail_status;
static int batch_count;
static char batch_bodies[LIST_RECORD_MAX][BATCH_BODY_MAX];
static char batch_id_tokens[LIST_RECORD_MAX][FIREBASE_TOKEN_SIZE];
static network_settings_t fake_network;
static cloud_settings_t fake_active_settings;

static void record_call(fake_call_t call)
{
    assert(recorded_call_count < CALL_MAX);
    recorded_calls[recorded_call_count++] = call;
}

static void reset_fakes(void)
{
    memset(recorded_calls, 0, sizeof(recorded_calls));
    recorded_call_count = 0;
    log_length = 0;
    log_text[0] = 0;
    ensure_access_result = true;
    force_refresh_result = true;
    issue_status = 200;
    issue_count = 0;
    issue_event_access[0] = 0;
    sign_in_count = 0;
    sign_in_custom_token[0] = 0;
    refresh_count = 0;
    refresh_result = true;
    list_failures = 0;
    list_fail_status = 0;
    list_count = 0;
    memset(list_paths, 0, sizeof(list_paths));
    memset(list_queries, 0, sizeof(list_queries));
    memset(list_id_tokens, 0, sizeof(list_id_tokens));
    memset(list_bodies, 0, sizeof(list_bodies));
    list_body_count = 0;
    list_body_read_index = 0;
    batch_failures = 0;
    batch_fail_status = 0;
    batch_count = 0;
    memset(batch_bodies, 0, sizeof(batch_bodies));
    memset(batch_id_tokens, 0, sizeof(batch_id_tokens));
    memset(&fake_network, 0, sizeof(fake_network));
    snprintf(fake_network.signaling_url, sizeof(fake_network.signaling_url),
             "%s", "http://bridge.test");
    memset(&fake_active_settings, 0, sizeof(fake_active_settings));
}

static void assert_call(size_t index, fake_call_t expected)
{
    assert(index < recorded_call_count);
    assert(recorded_calls[index] == expected);
}

static void assert_logs_hide_tokens(void)
{
    const char *const secrets[] = {
        EVENT_ACCESS_SECRET, CUSTOM_TOKEN_SECRET, OLD_ID_TOKEN_SECRET,
        SIGNIN_ID_TOKEN_SECRET, REFRESHED_ID_TOKEN_SECRET, REFRESH_TOKEN_SECRET,
    };
    for (size_t i = 0; i < sizeof(secrets) / sizeof(secrets[0]); i++)
        assert(!strstr(log_text, secrets[i]));
}

void cloud_test_log(const char *level, const char *tag, const char *fmt, ...)
{
    int used = snprintf(log_text + log_length, sizeof(log_text) - log_length,
                        "[%s] %s: ", level, tag);
    if (used > 0) log_length += (size_t)used;
    if (log_length >= sizeof(log_text)) log_length = sizeof(log_text) - 1;
    log_text[log_length] = 0;
    va_list args;
    va_start(args, fmt);
    int written = vsnprintf(log_text + log_length, sizeof(log_text) - log_length, fmt, args);
    va_end(args);
    if (written > 0) log_length += (size_t)written;
    if (log_length >= sizeof(log_text)) log_length = sizeof(log_text) - 1;
    log_text[log_length] = 0;
    if (log_length + 1 < sizeof(log_text)) {
        log_text[log_length++] = '\n';
        log_text[log_length] = 0;
    }
}

bool firebase_issue_custom_token(const char *signaling_url, const char *event_access,
                                 char *custom_token, size_t size, int *status)
{
    (void)signaling_url;
    record_call(CALL_ISSUE_TOKEN);
    issue_count++;
    snprintf(issue_event_access, sizeof(issue_event_access), "%s", event_access);
    snprintf(custom_token, size, "%s", CUSTOM_TOKEN_SECRET);
    if (status) *status = issue_status;
    return issue_status == 200;
}

bool firebase_sign_in(const cloud_settings_t *settings, const char *custom_token,
                      firebase_session_t *session)
{
    record_call(CALL_SIGN_IN);
    sign_in_count++;
    snprintf(sign_in_custom_token, sizeof(sign_in_custom_token), "%s", custom_token);
    snprintf(session->id_token, sizeof(session->id_token), "%s", SIGNIN_ID_TOKEN_SECRET);
    snprintf(session->refresh_token, sizeof(session->refresh_token), "%s",
             REFRESH_TOKEN_SECRET);
    session->id_token_expires_at = (int64_t)time(NULL) + 3600;
    session->event_access_obtained_at = settings->event_access_obtained_at;
    session->event_access_expires_at = settings->event_access_expires_at;
    return true;
}

bool firebase_refresh(const cloud_settings_t *settings, firebase_session_t *session)
{
    (void)settings;
    record_call(CALL_REFRESH);
    refresh_count++;
    if (!refresh_result) return false;
    snprintf(session->id_token, sizeof(session->id_token), "%s",
             REFRESHED_ID_TOKEN_SECRET);
    session->id_token_expires_at = (int64_t)time(NULL) + 3600;
    return true;
}

bool firebase_firestore_list(const cloud_settings_t *settings,
                             const firebase_session_t *session,
                             const char *collection_path, const char *query,
                             char *out, size_t out_size, int *status)
{
    (void)settings;
    record_call(CALL_FIRESTORE_LIST);
    size_t index = list_count < LIST_RECORD_MAX ? (size_t)list_count
                                                : LIST_RECORD_MAX - 1;
    list_count++;
    snprintf(list_paths[index], sizeof(list_paths[index]), "%s",
             collection_path ? collection_path : "");
    snprintf(list_queries[index], sizeof(list_queries[index]), "%s",
             query ? query : "");
    snprintf(list_id_tokens[index], sizeof(list_id_tokens[index]), "%s",
             session->id_token);
    if (list_failures > 0) {
        list_failures--;
        if (status) *status = list_fail_status;
        return false;
    }
    if (out && out_size) {
        if (list_body_read_index < list_body_count) {
            snprintf(out, out_size, "%s", list_bodies[list_body_read_index]);
        } else {
            snprintf(out, out_size, "%s", "{\"documents\":[]}");
        }
    }
    list_body_read_index++;
    if (status) *status = 200;
    return true;
}

bool firebase_firestore_batch_write(const cloud_settings_t *settings,
                                    const firebase_session_t *session,
                                    const char *body, int *status)
{
    (void)settings;
    record_call(CALL_FIRESTORE_BATCH);
    size_t index = batch_count < LIST_RECORD_MAX ? (size_t)batch_count
                                                 : LIST_RECORD_MAX - 1;
    batch_count++;
    snprintf(batch_bodies[index], sizeof(batch_bodies[index]), "%s", body);
    snprintf(batch_id_tokens[index], sizeof(batch_id_tokens[index]), "%s",
             session->id_token);
    if (batch_failures > 0) {
        batch_failures--;
        if (status) *status = batch_fail_status;
        return false;
    }
    if (status) *status = 200;
    return true;
}

void device_auth_worker_initialize(void) { }
void device_auth_process_requests(void) { }

bool device_auth_ensure_access(void)
{
    record_call(CALL_ENSURE_ACCESS);
    return ensure_access_result;
}

bool device_auth_force_refresh(void)
{
    record_call(CALL_FORCE_REFRESH);
    return force_refresh_result;
}

const network_settings_t *network_settings_active(void)
{
    return &fake_network;
}

const cloud_settings_t *cloud_settings_active(void)
{
    return &fake_active_settings;
}

bool cloud_settings_valid(const cloud_settings_t *settings)
{
    (void)settings;
    return true;
}

bool webrtc_video_active(void)
{
    return false;
}

bool webrtc_submit_offer(const char *sdp, const char *session_id)
{
    (void)sdp;
    (void)session_id;
    return false;
}

bool webrtc_take_answer(char **sdp, char *session_id, size_t size)
{
    (void)sdp;
    (void)session_id;
    (void)size;
    return false;
}

void *heap_caps_malloc(size_t size, unsigned caps)
{
    (void)caps;
    return malloc(size);
}

uint32_t esp_random(void)
{
    static uint32_t value = 0x10203040;
    return value += 0x01010101;
}

void esp_sntp_setoperatingmode(esp_sntp_operatingmode_t mode)
{
    (void)mode;
}

void esp_sntp_setservername(unsigned index, const char *server)
{
    (void)index;
    (void)server;
}

void esp_sntp_init(void)
{
}

int64_t esp_timer_get_time(void)
{
    return 0;
}

void vTaskDelay(TickType_t ticks)
{
    (void)ticks;
}

void vTaskDelete(TaskHandle_t task)
{
    (void)task;
}

int xTaskCreatePinnedToCore(void (*task)(void *), const char *name, unsigned stack,
                            void *arg, unsigned priority, TaskHandle_t *handle,
                            int core)
{
    (void)task;
    (void)name;
    (void)stack;
    (void)arg;
    (void)priority;
    (void)handle;
    (void)core;
    return pdPASS;
}

static void make_settings(cloud_settings_t *settings)
{
    memset(settings, 0, sizeof(*settings));
    settings->version = CLOUD_SETTINGS_VERSION;
    snprintf(settings->event_access, sizeof(settings->event_access), "%s",
             EVENT_ACCESS_SECRET);
    settings->event_access_obtained_at = 1000;
    settings->event_access_expires_at = 2000;
    snprintf(settings->tenant_id, sizeof(settings->tenant_id), "%s", "tenant-1");
    snprintf(settings->event_id, sizeof(settings->event_id), "%s", "event-1");
    snprintf(settings->edge_device_id, sizeof(settings->edge_device_id), "%s",
             "0123456789abcdef");
    snprintf(settings->firebase_project_id, sizeof(settings->firebase_project_id),
             "%s", "project-1");
    snprintf(settings->firebase_api_key, sizeof(settings->firebase_api_key),
             "%s", "api-key-1");
}

static void make_session(const cloud_settings_t *settings, firebase_session_t *session,
                         int64_t id_token_expires_at)
{
    memset(session, 0, sizeof(*session));
    snprintf(session->id_token, sizeof(session->id_token), "%s", OLD_ID_TOKEN_SECRET);
    snprintf(session->refresh_token, sizeof(session->refresh_token), "%s",
             REFRESH_TOKEN_SECRET);
    session->id_token_expires_at = id_token_expires_at;
    session->event_access_obtained_at = settings->event_access_obtained_at;
    session->event_access_expires_at = settings->event_access_expires_at;
}

static void rotated_event_access_reissues_without_refresh(void)
{
    reset_fakes();
    cloud_settings_t settings;
    make_settings(&settings);
    firebase_session_t session;
    make_session(&settings, &session, (int64_t)time(NULL) + 30);
    session.event_access_obtained_at = 900;
    session.event_access_expires_at = 1900;

    assert(ensure_session(&settings, &session));
    assert(recorded_call_count == 3);
    assert_call(0, CALL_ENSURE_ACCESS);
    assert_call(1, CALL_ISSUE_TOKEN);
    assert_call(2, CALL_SIGN_IN);
    assert(refresh_count == 0);
    assert(issue_count == 1);
    assert(sign_in_count == 1);
    assert(!strcmp(issue_event_access, EVENT_ACCESS_SECRET));
    assert(!strcmp(sign_in_custom_token, CUSTOM_TOKEN_SECRET));
    assert(!strcmp(session.id_token, SIGNIN_ID_TOKEN_SECRET));
    assert(session.event_access_obtained_at == settings.event_access_obtained_at);
    assert(session.event_access_expires_at == settings.event_access_expires_at);
    assert_logs_hide_tokens();
}

static void unchanged_near_expiry_uses_refresh(void)
{
    reset_fakes();
    cloud_settings_t settings;
    make_settings(&settings);
    firebase_session_t session;
    make_session(&settings, &session, (int64_t)time(NULL) + 30);

    assert(ensure_session(&settings, &session));
    assert(recorded_call_count == 2);
    assert_call(0, CALL_ENSURE_ACCESS);
    assert_call(1, CALL_REFRESH);
    assert(refresh_count == 1);
    assert(issue_count == 0);
    assert(sign_in_count == 0);
    assert(!strcmp(session.id_token, REFRESHED_ID_TOKEN_SECRET));
    assert_logs_hide_tokens();
}

static void unchanged_valid_token_is_used(void)
{
    reset_fakes();
    cloud_settings_t settings;
    make_settings(&settings);
    firebase_session_t session;
    make_session(&settings, &session, (int64_t)time(NULL) + 3600);

    assert(ensure_session(&settings, &session));
    assert(recorded_call_count == 1);
    assert_call(0, CALL_ENSURE_ACCESS);
    assert(refresh_count == 0);
    assert(issue_count == 0);
    assert(sign_in_count == 0);
    assert_logs_hide_tokens();
}

static void firestore_auth_failure_reissues_and_retries(int fail_status)
{
    reset_fakes();
    cloud_settings_t settings;
    make_settings(&settings);
    firebase_session_t session;
    make_session(&settings, &session, (int64_t)time(NULL) + 3600);
    list_failures = 1;
    list_fail_status = fail_status;
    const char *path = "tenants/tenant-1/events/event-1/edgeDevices/0123456789abcdef/sessions";
    const char *query = "?pageSize=10";
    char body[512] = {0};
    int status = 0;

    assert(firestore_list(&settings, &session, path, query, body, sizeof(body), &status));
    assert(status == 200);
    assert(recorded_call_count == 5);
    assert_call(0, CALL_FIRESTORE_LIST);
    assert_call(1, CALL_ENSURE_ACCESS);
    assert_call(2, CALL_ISSUE_TOKEN);
    assert_call(3, CALL_SIGN_IN);
    assert_call(4, CALL_FIRESTORE_LIST);
    assert(list_count == 2);
    assert(refresh_count == 0);
    assert(issue_count == 1);
    assert(sign_in_count == 1);
    for (int i = 0; i < 2; i++) {
        assert(!strcmp(list_paths[i], path));
        assert(!strcmp(list_queries[i], query));
    }
    assert(!strcmp(list_id_tokens[0], OLD_ID_TOKEN_SECRET));
    assert(!strcmp(list_id_tokens[1], SIGNIN_ID_TOKEN_SECRET));
    assert(strstr(body, "documents"));
    assert_logs_hide_tokens();
}

static void firestore_auth_failure_retries_only_once(void)
{
    reset_fakes();
    cloud_settings_t settings;
    make_settings(&settings);
    firebase_session_t session;
    make_session(&settings, &session, (int64_t)time(NULL) + 3600);
    list_failures = 2;
    list_fail_status = 401;
    char body[512] = {0};
    int status = 0;

    assert(!firestore_list(&settings, &session, "sessions", "?pageSize=10",
                           body, sizeof(body), &status));
    assert(status == 401);
    assert(recorded_call_count == 5);
    assert_call(0, CALL_FIRESTORE_LIST);
    assert_call(1, CALL_ENSURE_ACCESS);
    assert_call(2, CALL_ISSUE_TOKEN);
    assert_call(3, CALL_SIGN_IN);
    assert_call(4, CALL_FIRESTORE_LIST);
    assert(list_count == 2);
    assert(refresh_count == 0);
    assert(issue_count == 1);
    assert_logs_hide_tokens();
}

static void write_answer_retries_the_same_request(void)
{
    reset_fakes();
    cloud_settings_t settings;
    make_settings(&settings);
    firebase_session_t session;
    make_session(&settings, &session, (int64_t)time(NULL) + 3600);
    batch_failures = 1;
    batch_fail_status = 403;
    int status = 0;

    assert(write_answer(&settings, &session, "session-1", "v=0\r\nsdp", &status));
    assert(status == 200);
    assert(recorded_call_count == 5);
    assert_call(0, CALL_FIRESTORE_BATCH);
    assert_call(1, CALL_ENSURE_ACCESS);
    assert_call(2, CALL_ISSUE_TOKEN);
    assert_call(3, CALL_SIGN_IN);
    assert_call(4, CALL_FIRESTORE_BATCH);
    assert(batch_count == 2);
    assert(!strcmp(batch_bodies[0], batch_bodies[1]));
    assert(!strcmp(batch_id_tokens[0], OLD_ID_TOKEN_SECRET));
    assert(!strcmp(batch_id_tokens[1], SIGNIN_ID_TOKEN_SECRET));
    assert(refresh_count == 0);
    assert(issue_count == 1);
    assert_logs_hide_tokens();
}

static void auth_recovery_cooldown_suppresses_repeated_reissue(void)
{
    reset_fakes();
    cloud_settings_t settings;
    make_settings(&settings);
    firebase_session_t session;
    make_session(&settings, &session, (int64_t)time(NULL) + 3600);
    list_failures = 10;
    list_fail_status = 403;
    char body[512] = {0};
    int status = 0;
    int64_t blocked_until = 0;

    assert(!firestore_list_recovering(&settings, &session, "sessions", "?pageSize=10",
                                      body, sizeof(body), &status, 1000,
                                      &blocked_until));
    assert(status == 403);
    assert(blocked_until == 1000 + AUTH_RECOVERY_COOLDOWN_MS);
    assert(list_count == 2);
    assert(issue_count == 1);
    assert(sign_in_count == 1);

    status = 0;
    assert(!firestore_list_recovering(&settings, &session, "sessions", "?pageSize=10",
                                      body, sizeof(body), &status, 2000,
                                      &blocked_until));
    assert(status == 403);
    assert(list_count == 3);
    assert(issue_count == 1);
    assert(sign_in_count == 1);
    assert(blocked_until == 1000 + AUTH_RECOVERY_COOLDOWN_MS);

    status = 0;
    assert(!firestore_list_recovering(&settings, &session, "sessions", "?pageSize=10",
                                      body, sizeof(body), &status,
                                      1000 + AUTH_RECOVERY_COOLDOWN_MS,
                                      &blocked_until));
    assert(status == 403);
    assert(list_count == 5);
    assert(issue_count == 2);
    assert(sign_in_count == 2);
    assert(blocked_until == 1000 + AUTH_RECOVERY_COOLDOWN_MS * 2);
    assert_logs_hide_tokens();
}

static void write_answer_auth_cooldown_suppresses_repeated_reissue(void)
{
    reset_fakes();
    cloud_settings_t settings;
    make_settings(&settings);
    firebase_session_t session;
    make_session(&settings, &session, (int64_t)time(NULL) + 3600);
    batch_failures = 10;
    batch_fail_status = 401;
    int status = 0;
    int64_t blocked_until = 0;

    assert(!write_answer_recovering(&settings, &session, "session-1", "v=0\r\nsdp",
                                    &status, 1000, &blocked_until));
    assert(status == 401);
    assert(blocked_until == 1000 + AUTH_RECOVERY_COOLDOWN_MS);
    assert(batch_count == 2);
    assert(issue_count == 1);
    assert(sign_in_count == 1);

    status = 0;
    assert(!write_answer_recovering(&settings, &session, "session-1", "v=0\r\nsdp",
                                    &status, 2000, &blocked_until));
    assert(status == 401);
    assert(batch_count == 3);
    assert(issue_count == 1);
    assert(sign_in_count == 1);
    assert(blocked_until == 1000 + AUTH_RECOVERY_COOLDOWN_MS);
    assert_logs_hide_tokens();
}

static const int64_t TEST_NOW = 1797422400; /* 2026-12-16T12:00:00Z */

static void format_utc(int64_t epoch, char *out, size_t size)
{
    time_t value = (time_t)epoch;
    struct tm *utc = gmtime(&value);
    assert(utc);
    int written = snprintf(out, size, "%04d-%02d-%02dT%02d:%02d:%02dZ",
                           utc->tm_year + 1900, utc->tm_mon + 1, utc->tm_mday,
                           utc->tm_hour, utc->tm_min, utc->tm_sec);
    assert(written > 0 && (size_t)written < size);
}

static void format_utc_fraction(int64_t epoch, const char *fraction,
                                char *out, size_t size)
{
    char base[CREATED_AT_SIZE];
    format_utc(epoch, base, sizeof(base));
    size_t length = strlen(base);
    assert(length > 0 && base[length - 1] == 'Z');
    int written = snprintf(out, size, "%.*s%s", (int)(length - 1), base, fraction);
    assert(written > 0 && (size_t)written < size);
}

static rfc3339_time_t parse_ok(const char *text)
{
    rfc3339_time_t parsed = {0};
    assert(parse_rfc3339_utc(text, &parsed));
    return parsed;
}

static void assert_time(rfc3339_time_t actual, int64_t seconds, uint32_t nanos)
{
    assert(actual.seconds == seconds);
    assert(actual.nanos == nanos);
}

static cJSON *make_documents_root(cJSON **documents_out)
{
    cJSON *root = cJSON_CreateObject();
    assert(root);
    cJSON *documents = cJSON_AddArrayToObject(root, "documents");
    assert(documents);
    *documents_out = documents;
    return root;
}

static void add_session_document(cJSON *documents, const char *id,
                                 const char *status, const char *created_at)
{
    cJSON *document = cJSON_CreateObject();
    assert(document);
    char name[256];
    int written = snprintf(name, sizeof(name),
                           "projects/project-1/databases/(default)/documents/tenants/"
                           "tenant-1/events/event-1/edgeDevices/0123456789abcdef/"
                           "sessions/%s", id);
    assert(written > 0 && (size_t)written < sizeof(name));
    cJSON_AddStringToObject(document, "name", name);
    cJSON *fields = cJSON_AddObjectToObject(document, "fields");
    assert(fields);
    cJSON *status_entry = cJSON_AddObjectToObject(fields, "status");
    cJSON_AddStringToObject(status_entry, "stringValue", status);
    cJSON *created_entry = cJSON_AddObjectToObject(fields, "createdAt");
    if (created_at) cJSON_AddStringToObject(created_entry, "timestampValue", created_at);
    cJSON_AddItemToArray(documents, document);
}

static bool find_session_in_root(cJSON *root, int64_t now_seconds,
                                 const rfc3339_time_t *handled,
                                 char *session, size_t session_size,
                                 rfc3339_time_t *created)
{
    char *body = cJSON_PrintUnformatted(root);
    assert(body);
    cJSON_Delete(root);
    rfc3339_time_t now = {now_seconds, 0};
    bool found = find_new_session(body, handled, &now, session, session_size,
                                  created);
    free(body);
    return found;
}

static bool single_session_doc_found(const char *id, const char *created_at,
                                     int64_t now_seconds,
                                     const rfc3339_time_t *handled)
{
    cJSON *documents = NULL;
    cJSON *root = make_documents_root(&documents);
    add_session_document(documents, id, "requested", created_at);
    char session[SESSION_ID_SIZE] = {0};
    rfc3339_time_t created = {0};
    bool found = find_session_in_root(root, now_seconds, handled, session,
                                      sizeof(session), &created);
    if (found) assert(!strcmp(session, id));
    return found;
}

static void timestamp_parser_accepts_and_rejects(void)
{
    rfc3339_time_t parsed = {0};
    assert(parse_rfc3339_utc("1970-01-01T00:00:00Z", &parsed));
    assert_time(parsed, 0, 0);
    assert(parse_rfc3339_utc("2000-02-29T00:00:00Z", &parsed));
    assert_time(parsed, 951782400, 0);
    assert(parse_rfc3339_utc("2024-03-01T00:00:00.123456Z", &parsed));
    assert_time(parsed, 1709251200, 123456000);
    assert(parse_rfc3339_utc("2026-12-16T12:00:00Z", &parsed));
    assert_time(parsed, TEST_NOW, 0);

    const struct {
        const char *text;
        uint32_t nanos;
    } fractions[] = {
        {"2024-03-01T00:00:00.1Z", 100000000},
        {"2024-03-01T00:00:00.12Z", 120000000},
        {"2024-03-01T00:00:00.123Z", 123000000},
        {"2024-03-01T00:00:00.12345678Z", 123456780},
        {"2024-03-01T00:00:00.123456789Z", 123456789},
        {"2024-03-01T00:00:00.000000001Z", 1},
    };
    for (size_t i = 0; i < sizeof(fractions) / sizeof(fractions[0]); i++) {
        assert(parse_rfc3339_utc(fractions[i].text, &parsed));
        assert_time(parsed, 1709251200, fractions[i].nanos);
    }

    const char *const invalid[] = {
        "", "2026-12-16T12:00:00", "2026-12-16 12:00:00Z",
        "2026-13-01T00:00:00Z", "2026-00-01T00:00:00Z",
        "2026-01-00T00:00:00Z", "2026-02-29T00:00:00Z",
        "2024-02-30T00:00:00Z", "2024-01-01T24:00:00Z",
        "2024-01-01T00:60:00Z", "2024-01-01T00:00:60Z",
        "2024-01-01T00:00:00.Z", "2024-01-01T00:00:00+00:00",
        "2024-01-01T00:00:00Zx", "1969-12-31T23:59:59Z",
        "2024-01-01T00:00:00.123456", "abcd-01-01T00:00:00Z",
        "2024-01-01T00:00:00z", "2024-01-01T00:00:00.1234567890Z",
    };
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
        parsed.seconds = 123;
        parsed.nanos = 456;
        assert(!parse_rfc3339_utc(invalid[i], &parsed));
        assert(!parse_rfc3339_utc(NULL, &parsed));
    }
}

static void fresh_requested_session_selects_newest(void)
{
    rfc3339_time_t now = parse_ok("2026-12-16T12:00:00Z");
    char older[CREATED_AT_SIZE], middle[CREATED_AT_SIZE], newest[CREATED_AT_SIZE];
    format_utc(now.seconds - 120, older, sizeof(older));
    format_utc(now.seconds - 60, middle, sizeof(middle));
    format_utc(now.seconds - 10, newest, sizeof(newest));
    cJSON *documents = NULL;
    cJSON *root = make_documents_root(&documents);
    add_session_document(documents, "s-newest", "requested", newest);
    add_session_document(documents, "s-older", "requested", older);
    add_session_document(documents, "s-other-status", "accepted", newest);
    add_session_document(documents, "s-middle", "requested", middle);
    char session[SESSION_ID_SIZE] = {0};
    rfc3339_time_t created = {0};
    assert(find_session_in_root(root, now.seconds, NULL, session, sizeof(session),
                                &created));
    assert(!strcmp(session, "s-newest"));
    assert(compare_rfc3339_time(&created, &(rfc3339_time_t){0}) > 0);
    rfc3339_time_t expected = parse_ok(newest);
    assert(compare_rfc3339_time(&created, &expected) == 0);
}

static void stale_requested_session_is_ignored(void)
{
    char stale[CREATED_AT_SIZE], fresh[CREATED_AT_SIZE];
    format_utc(TEST_NOW - 3600, stale, sizeof(stale));
    format_utc(TEST_NOW - 30, fresh, sizeof(fresh));
    cJSON *documents = NULL;
    cJSON *root = make_documents_root(&documents);
    add_session_document(documents, "s-stale", "requested", stale);
    add_session_document(documents, "s-fresh", "requested", fresh);
    char session[SESSION_ID_SIZE] = {0};
    rfc3339_time_t created = {0};
    assert(find_session_in_root(root, TEST_NOW, NULL, session, sizeof(session),
                                &created));
    assert(!strcmp(session, "s-fresh"));
    rfc3339_time_t expected = parse_ok(fresh);
    assert(compare_rfc3339_time(&created, &expected) == 0);

    documents = NULL;
    root = make_documents_root(&documents);
    add_session_document(documents, "s-stale-only", "requested", stale);
    session[0] = 0;
    created = (rfc3339_time_t){0};
    assert(!find_session_in_root(root, TEST_NOW, NULL, session, sizeof(session),
                                 &created));
}

static void session_age_boundary_is_300_seconds(void)
{
    char at_limit[CREATED_AT_SIZE], over_limit[CREATED_AT_SIZE];
    format_utc(TEST_NOW - 300, at_limit, sizeof(at_limit));
    format_utc(TEST_NOW - 301, over_limit, sizeof(over_limit));
    assert(single_session_doc_found("s-300", at_limit, TEST_NOW, NULL));
    assert(!single_session_doc_found("s-301", over_limit, TEST_NOW, NULL));

    char exact_fraction[CREATED_AT_SIZE], just_under[CREATED_AT_SIZE];
    char just_over[CREATED_AT_SIZE], over_by_two_nanos[CREATED_AT_SIZE];
    format_utc_fraction(TEST_NOW - 300, ".000000000Z", exact_fraction,
                        sizeof(exact_fraction));
    format_utc_fraction(TEST_NOW - 300, ".000000001Z", just_under,
                        sizeof(just_under));
    format_utc_fraction(TEST_NOW - 301, ".999999999Z", just_over,
                        sizeof(just_over));
    format_utc_fraction(TEST_NOW - 301, ".999999998Z", over_by_two_nanos,
                        sizeof(over_by_two_nanos));
    assert(single_session_doc_found("s-300-exact", exact_fraction, TEST_NOW, NULL));
    assert(single_session_doc_found("s-299-under", just_under, TEST_NOW, NULL));
    assert(!single_session_doc_found("s-300-over", just_over, TEST_NOW, NULL));
    assert(!single_session_doc_found("s-300-over-2", over_by_two_nanos,
                                     TEST_NOW, NULL));
}

static void future_skew_and_invalid_timestamps_are_ignored(void)
{
    char within_skew[CREATED_AT_SIZE], over_skew[CREATED_AT_SIZE];
    char far_future[CREATED_AT_SIZE];
    format_utc(TEST_NOW + 60, within_skew, sizeof(within_skew));
    format_utc(TEST_NOW + 61, over_skew, sizeof(over_skew));
    format_utc(TEST_NOW + 86400, far_future, sizeof(far_future));
    char exact_future[CREATED_AT_SIZE], over_future[CREATED_AT_SIZE];
    char under_future[CREATED_AT_SIZE];
    format_utc_fraction(TEST_NOW + 60, ".000000000Z", exact_future,
                        sizeof(exact_future));
    format_utc_fraction(TEST_NOW + 60, ".000000001Z", over_future,
                        sizeof(over_future));
    format_utc_fraction(TEST_NOW + 59, ".999999999Z", under_future,
                        sizeof(under_future));

    assert(single_session_doc_found("s-skew-60", within_skew, TEST_NOW, NULL));
    assert(single_session_doc_found("s-skew-60-exact", exact_future, TEST_NOW, NULL));
    assert(single_session_doc_found("s-skew-under", under_future, TEST_NOW, NULL));
    assert(!single_session_doc_found("s-skew-60-over", over_future, TEST_NOW, NULL));

    const char *const rejected[] = {
        over_skew, far_future, "not-a-timestamp", "2026-12-16T12:00:00",
        "2026-02-29T12:00:00Z",
    };
    for (size_t i = 0; i < sizeof(rejected) / sizeof(rejected[0]); i++) {
        assert(!single_session_doc_found("s-rejected", rejected[i], TEST_NOW, NULL));
    }

    /* Clock still at 1970 (before SNTP sync): real sessions look far future. */
    assert(!single_session_doc_found("s-future-for-unsynced",
                                     "2026-12-16T12:00:00Z", 0, NULL));
}

static void fractional_timestamps_choose_newest_and_filter_handled(void)
{
    char three[CREATED_AT_SIZE], six[CREATED_AT_SIZE];
    char eight[CREATED_AT_SIZE], nine[CREATED_AT_SIZE];
    format_utc_fraction(TEST_NOW - 10, ".123Z", three, sizeof(three));
    format_utc_fraction(TEST_NOW - 10, ".123456Z", six, sizeof(six));
    format_utc_fraction(TEST_NOW - 10, ".12345678Z", eight, sizeof(eight));
    format_utc_fraction(TEST_NOW - 10, ".123456789Z", nine, sizeof(nine));

    cJSON *documents = NULL;
    cJSON *root = make_documents_root(&documents);
    add_session_document(documents, "s-three", "requested", three);
    add_session_document(documents, "s-nine", "requested", nine);
    add_session_document(documents, "s-six", "requested", six);
    add_session_document(documents, "s-eight", "requested", eight);
    char session[SESSION_ID_SIZE] = {0};
    rfc3339_time_t created = {0};
    assert(find_session_in_root(root, TEST_NOW, NULL, session, sizeof(session),
                                &created));
    assert(!strcmp(session, "s-nine"));
    assert_time(created, TEST_NOW - 10, 123456789);

    char handled_text[CREATED_AT_SIZE], older[CREATED_AT_SIZE];
    char same[CREATED_AT_SIZE], newer[CREATED_AT_SIZE];
    format_utc_fraction(TEST_NOW - 100, ".123456000Z", handled_text,
                        sizeof(handled_text));
    format_utc_fraction(TEST_NOW - 100, ".123455999Z", older, sizeof(older));
    format_utc_fraction(TEST_NOW - 100, ".123456000Z", same, sizeof(same));
    format_utc_fraction(TEST_NOW - 100, ".123456001Z", newer, sizeof(newer));
    rfc3339_time_t handled = parse_ok(handled_text);

    documents = NULL;
    root = make_documents_root(&documents);
    add_session_document(documents, "s-older", "requested", older);
    add_session_document(documents, "s-same", "requested", same);
    add_session_document(documents, "s-newer", "requested", newer);
    session[0] = 0;
    created = (rfc3339_time_t){0};
    assert(find_session_in_root(root, TEST_NOW, &handled, session, sizeof(session),
                                &created));
    assert(!strcmp(session, "s-newer"));
    assert_time(created, TEST_NOW - 100, 123456001);

    documents = NULL;
    root = make_documents_root(&documents);
    add_session_document(documents, "s-older-only", "requested", older);
    add_session_document(documents, "s-same-only", "requested", same);
    session[0] = 0;
    created = (rfc3339_time_t){0};
    assert(!find_session_in_root(root, TEST_NOW, &handled, session,
                                 sizeof(session), &created));
}

static void handled_created_still_filters_fresh_sessions(void)
{
    char handled_text[CREATED_AT_SIZE], newer[CREATED_AT_SIZE];
    format_utc(TEST_NOW - 200, handled_text, sizeof(handled_text));
    format_utc(TEST_NOW - 150, newer, sizeof(newer));
    rfc3339_time_t handled = parse_ok(handled_text);

    cJSON *documents = NULL;
    cJSON *root = make_documents_root(&documents);
    add_session_document(documents, "s-handled", "requested", handled_text);
    add_session_document(documents, "s-newer", "requested", newer);
    char session[SESSION_ID_SIZE] = {0};
    rfc3339_time_t created = {0};
    assert(find_session_in_root(root, TEST_NOW, &handled, session, sizeof(session),
                                &created));
    assert(!strcmp(session, "s-newer"));
    rfc3339_time_t expected = parse_ok(newer);
    assert(compare_rfc3339_time(&created, &expected) == 0);

    documents = NULL;
    root = make_documents_root(&documents);
    add_session_document(documents, "s-handled-only", "requested", handled_text);
    session[0] = 0;
    created = (rfc3339_time_t){0};
    assert(!find_session_in_root(root, TEST_NOW, &handled, session, sizeof(session),
                                 &created));
}

static void device_clock_skew_limitation_is_explicit(void)
{
    char old_created[CREATED_AT_SIZE], just_created[CREATED_AT_SIZE];
    format_utc(TEST_NOW - 480, old_created, sizeof(old_created));
    format_utc(TEST_NOW, just_created, sizeof(just_created));

    /* Device clock 3 minutes behind real time: an 8-minute-old session looks
     * 300 seconds old and is still accepted. The future-skew check is not a
     * substitute for SNTP synchronization when the clock is only slightly off. */
    assert(single_session_doc_found("s-looks-fresh", old_created,
                                    TEST_NOW - 180, NULL));
    /* Device clock more than 60 seconds behind rejects a just-created session. */
    assert(!single_session_doc_found("s-just-created", just_created,
                                     TEST_NOW - 61, NULL));
    assert(single_session_doc_found("s-just-created", just_created,
                                    TEST_NOW - 60, NULL));
    /* Clock near epoch 0 (before first SNTP sync) rejects real sessions. */
    assert(!single_session_doc_found("s-unsynced", just_created, 0, NULL));
}

static void queue_list_body(const char *body)
{
    assert(list_body_count < LIST_RECORD_MAX);
    int written = snprintf(list_bodies[list_body_count], sizeof(list_bodies[0]),
                           "%s", body);
    assert(written > 0 && (size_t)written < sizeof(list_bodies[0]));
    list_body_count++;
}

static void queue_sessions_page(const char *next_page_token, const char *id,
                                const char *created_at)
{
    cJSON *documents = NULL;
    cJSON *root = make_documents_root(&documents);
    if (id) add_session_document(documents, id, "requested", created_at);
    if (next_page_token)
        cJSON_AddStringToObject(root, "nextPageToken", next_page_token);
    char *body = cJSON_PrintUnformatted(root);
    assert(body);
    queue_list_body(body);
    free(body);
    cJSON_Delete(root);
}

static void session_poll_paginates_bounded_until_fresh(void)
{
    const char *base =
        "tenants/tenant-1/events/event-1/edgeDevices/0123456789abcdef";
    char stale[CREATED_AT_SIZE], fresh[CREATED_AT_SIZE];
    format_utc(TEST_NOW - 3600, stale, sizeof(stale));
    format_utc(TEST_NOW - 10, fresh, sizeof(fresh));
    char response[LIST_BODY_MAX];

    reset_fakes();
    cloud_settings_t settings;
    make_settings(&settings);
    firebase_session_t session;
    make_session(&settings, &session, (int64_t)time(NULL) + 3600);
    rfc3339_time_t now_time = {TEST_NOW, 0};
    char id[SESSION_ID_SIZE] = {0};
    rfc3339_time_t created = {0};
    int64_t blocked = 0;

    queue_sessions_page("tok/1+abc==", "s-stale", stale);
    queue_sessions_page(NULL, "s-fresh", fresh);
    assert(fetch_new_session(&settings, &session, base, response,
                             sizeof(response), NULL, &now_time, id, sizeof(id),
                             &created, TEST_NOW, &blocked));
    assert(!strcmp(id, "s-fresh"));
    assert_time(created, TEST_NOW - 10, 0);
    assert(list_count == 2);
    assert(!strcmp(list_paths[0],
                   "tenants/tenant-1/events/event-1/edgeDevices/0123456789abcdef/sessions"));
    assert(!strcmp(list_queries[0], "?pageSize=40"));
    assert(!strcmp(list_queries[1],
                   "?pageSize=40&pageToken=tok%2F1%2Babc%3D%3D"));
    assert(cloud_signaling_online());

    list_failures = 1;
    list_fail_status = 500;
    assert(!fetch_new_session(&settings, &session, base, response,
                              sizeof(response), NULL, &now_time, id, sizeof(id),
                              &created, TEST_NOW, &blocked));
    assert(!cloud_signaling_online());

    /* A fresh candidate on the first page does not stop the bounded scan:
     * the next page is still checked so a newer session there can win. */
    reset_fakes();
    make_session(&settings, &session, (int64_t)time(NULL) + 3600);
    queue_sessions_page("next-token", "s-first", fresh);
    queue_sessions_page(NULL, "s-second", fresh);
    id[0] = 0;
    created = (rfc3339_time_t){0};
    assert(fetch_new_session(&settings, &session, base, response,
                             sizeof(response), NULL, &now_time, id, sizeof(id),
                             &created, TEST_NOW, &blocked));
    assert(!strcmp(id, "s-first"));
    assert(list_count == 2);

    /* Only SESSION_MAX_PAGES pages are read when every page is stale. */
    reset_fakes();
    make_session(&settings, &session, (int64_t)time(NULL) + 3600);
    for (int page = 0; page < SESSION_MAX_PAGES; page++) {
        char token[32];
        snprintf(token, sizeof(token), "next-%d", page);
        queue_sessions_page(token, "s-stale", stale);
    }
    queue_sessions_page(NULL, "s-too-deep", fresh);
    id[0] = 0;
    created = (rfc3339_time_t){0};
    assert(!fetch_new_session(&settings, &session, base, response,
                              sizeof(response), NULL, &now_time, id, sizeof(id),
                              &created, TEST_NOW, &blocked));
    assert(!id[0]);
    assert(list_count == SESSION_MAX_PAGES);
}

static void session_poll_chooses_newest_fresh_across_pages(void)
{
    const char *base =
        "tenants/tenant-1/events/event-1/edgeDevices/0123456789abcdef";
    char page1_created[CREATED_AT_SIZE], page2_created[CREATED_AT_SIZE];
    char handled_text[CREATED_AT_SIZE];
    char response[LIST_BODY_MAX];
    reset_fakes();
    cloud_settings_t settings;
    make_settings(&settings);
    firebase_session_t session;
    make_session(&settings, &session, (int64_t)time(NULL) + 3600);
    rfc3339_time_t now_time = {TEST_NOW, 0};
    char id[SESSION_ID_SIZE] = {0};
    rfc3339_time_t created = {0};
    int64_t blocked = 0;

    /* Page 1 has the older fresh candidate (with nanoseconds), page 2 has the
     * globally newest one. */
    format_utc_fraction(TEST_NOW - 30, ".123456789Z", page1_created,
                        sizeof(page1_created));
    format_utc_fraction(TEST_NOW - 10, ".000000001Z", page2_created,
                        sizeof(page2_created));
    queue_sessions_page("page-2", "s-page1-older", page1_created);
    queue_sessions_page(NULL, "s-page2-newer", page2_created);
    assert(fetch_new_session(&settings, &session, base, response,
                             sizeof(response), NULL, &now_time, id, sizeof(id),
                             &created, TEST_NOW, &blocked));
    assert(!strcmp(id, "s-page2-newer"));
    assert_time(created, TEST_NOW - 10, 1);
    assert(list_count == 2);

    /* Newest on page 1, older on page 2: still picks page 1 after scanning. */
    reset_fakes();
    make_session(&settings, &session, (int64_t)time(NULL) + 3600);
    queue_sessions_page("page-2", "s-page1-newer", page2_created);
    queue_sessions_page(NULL, "s-page2-older", page1_created);
    id[0] = 0;
    created = (rfc3339_time_t){0};
    assert(fetch_new_session(&settings, &session, base, response,
                             sizeof(response), NULL, &now_time, id, sizeof(id),
                             &created, TEST_NOW, &blocked));
    assert(!strcmp(id, "s-page1-newer"));
    assert_time(created, TEST_NOW - 10, 1);
    assert(list_count == 2);

    /* Same second, 1 ns apart: parsed nanoseconds decide across pages. */
    reset_fakes();
    make_session(&settings, &session, (int64_t)time(NULL) + 3600);
    char almost[CREATED_AT_SIZE], one_ns_newer[CREATED_AT_SIZE];
    format_utc_fraction(TEST_NOW - 10, ".123456789Z", almost, sizeof(almost));
    format_utc_fraction(TEST_NOW - 10, ".123456790Z", one_ns_newer,
                        sizeof(one_ns_newer));
    queue_sessions_page("page-2", "s-almost", almost);
    queue_sessions_page(NULL, "s-one-ns-newer", one_ns_newer);
    id[0] = 0;
    created = (rfc3339_time_t){0};
    assert(fetch_new_session(&settings, &session, base, response,
                             sizeof(response), NULL, &now_time, id, sizeof(id),
                             &created, TEST_NOW, &blocked));
    assert(!strcmp(id, "s-one-ns-newer"));
    assert_time(created, TEST_NOW - 10, 123456790);
    assert(list_count == 2);

    /* Handled watermark is applied on every page; page 1's handled session is
     * skipped and page 2's newer fresh session wins. */
    reset_fakes();
    make_session(&settings, &session, (int64_t)time(NULL) + 3600);
    format_utc_fraction(TEST_NOW - 100, ".000000000Z", handled_text,
                        sizeof(handled_text));
    rfc3339_time_t handled = parse_ok(handled_text);
    queue_sessions_page("page-2", "s-handled", handled_text);
    queue_sessions_page(NULL, "s-later", page1_created);
    id[0] = 0;
    created = (rfc3339_time_t){0};
    assert(fetch_new_session(&settings, &session, base, response,
                             sizeof(response), &handled, &now_time, id,
                             sizeof(id), &created, TEST_NOW, &blocked));
    assert(!strcmp(id, "s-later"));
    assert_time(created, TEST_NOW - 30, 123456789);
    assert(list_count == 2);
}

static void session_poll_stops_on_repeated_page_token(void)
{
    const char *base =
        "tenants/tenant-1/events/event-1/edgeDevices/0123456789abcdef";
    char stale[CREATED_AT_SIZE];
    char response[LIST_BODY_MAX];
    format_utc(TEST_NOW - 3600, stale, sizeof(stale));
    reset_fakes();
    cloud_settings_t settings;
    make_settings(&settings);
    firebase_session_t session;
    make_session(&settings, &session, (int64_t)time(NULL) + 3600);
    rfc3339_time_t now_time = {TEST_NOW, 0};
    char id[SESSION_ID_SIZE] = {0};
    rfc3339_time_t created = {0};
    int64_t blocked = 0;

    queue_sessions_page("same-token", "s-stale-1", stale);
    queue_sessions_page("same-token", "s-stale-2", stale);
    queue_sessions_page(NULL, "s-never", stale);
    assert(!fetch_new_session(&settings, &session, base, response,
                              sizeof(response), NULL, &now_time, id, sizeof(id),
                              &created, TEST_NOW, &blocked));
    assert(!id[0]);
    assert(list_count == 2);
}

typedef struct {
    const char *id;
    const char *created_at;
} session_doc_t;

static void queue_sessions_docs(const char *next_page_token,
                                const session_doc_t *docs, size_t count)
{
    cJSON *documents = NULL;
    cJSON *root = make_documents_root(&documents);
    for (size_t i = 0; i < count; i++)
        add_session_document(documents, docs[i].id, "requested", docs[i].created_at);
    if (next_page_token)
        cJSON_AddStringToObject(root, "nextPageToken", next_page_token);
    char *body = cJSON_PrintUnformatted(root);
    assert(body);
    queue_list_body(body);
    free(body);
    cJSON_Delete(root);
}

static void make_waiting_target(cloud_signaling_state_t *state, const char *id,
                                const char *created_at)
{
    memset(state, 0, sizeof(*state));
    snprintf(state->target, sizeof(state->target), "%s", id);
    state->target_created = parse_ok(created_at);
    state->target_has_created = true;
    state->target_since = 1000;
}

static bool try_switch(cloud_signaling_state_t *state, bool active, int64_t now_ms)
{
    const char *base =
        "tenants/tenant-1/events/event-1/edgeDevices/0123456789abcdef";
    char response[LIST_BODY_MAX];
    cloud_settings_t settings;
    make_settings(&settings);
    firebase_session_t session;
    make_session(&settings, &session, (int64_t)time(NULL) + 3600);
    rfc3339_time_t now_time = {TEST_NOW, 0};
    int64_t blocked = 0;
    return switch_to_newer_session(&settings, &session, base, response,
                                   sizeof(response), state, active, &now_time,
                                   now_ms, &blocked);
}

static void waiting_target_switches_to_newer_fresh_session(void)
{
    const int64_t now_ms = 5000;
    char old_created[CREATED_AT_SIZE], new_created[CREATED_AT_SIZE];
    format_utc_fraction(TEST_NOW - 20, ".100000000Z", old_created,
                        sizeof(old_created));
    format_utc_fraction(TEST_NOW - 5, ".200000000Z", new_created,
                        sizeof(new_created));
    cloud_signaling_state_t state;
    make_waiting_target(&state, "s-old", old_created);
    state.write_sdp = malloc(8);
    assert(state.write_sdp);
    snprintf(state.write_sdp, 8, "%s", "v=0sdp");
    snprintf(state.write_session, sizeof(state.write_session), "%s", "s-old");

    reset_fakes();
    session_doc_t docs[] = {
        {"s-old", old_created},
        {"s-new", new_created},
    };
    queue_sessions_docs(NULL, docs, sizeof(docs) / sizeof(docs[0]));
    assert(try_switch(&state, false, now_ms));
    assert(!strcmp(state.target, "s-new"));
    assert_time(state.target_created, TEST_NOW - 5, 200000000);
    assert(state.target_has_created);
    assert(!state.offer_submitted);
    assert(!state.answer_written);
    assert(state.target_since == now_ms);
    assert(state.write_sdp == NULL);
    assert(!state.write_session[0]);
    assert(state.next_session_poll == 0);
    assert(state.next_signal_poll == 0);
    /* The replaced target stays handled, so it cannot be picked again. */
    assert(state.handled_has_created);
    assert_time(state.handled_created, TEST_NOW - 20, 100000000);
    assert(list_count == 1);
    assert(!strcmp(list_queries[0], "?pageSize=40"));
}

static void waiting_target_ignores_same_or_older_session(void)
{
    char old_created[CREATED_AT_SIZE], older_created[CREATED_AT_SIZE];
    format_utc_fraction(TEST_NOW - 20, ".100000000Z", old_created,
                        sizeof(old_created));
    format_utc_fraction(TEST_NOW - 100, ".000000000Z", older_created,
                        sizeof(older_created));
    cloud_signaling_state_t state;
    make_waiting_target(&state, "s-old", old_created);

    reset_fakes();
    session_doc_t same[] = {{"s-old", old_created}};
    queue_sessions_docs(NULL, same, 1);
    assert(!try_switch(&state, false, 5000));
    assert(!strcmp(state.target, "s-old"));
    assert(state.target_since == 1000);
    assert(!state.handled_has_created);
    assert(state.next_signal_poll == 0);

    reset_fakes();
    session_doc_t older[] = {{"s-older", older_created}};
    queue_sessions_docs(NULL, older, 1);
    assert(!try_switch(&state, false, 5000));
    assert(!strcmp(state.target, "s-old"));
    assert(state.target_since == 1000);
    assert(!state.handled_has_created);
}

static void active_or_submitted_target_is_not_switched(void)
{
    char old_created[CREATED_AT_SIZE], new_created[CREATED_AT_SIZE];
    format_utc_fraction(TEST_NOW - 20, ".100000000Z", old_created,
                        sizeof(old_created));
    format_utc_fraction(TEST_NOW - 5, ".200000000Z", new_created,
                        sizeof(new_created));
    cloud_signaling_state_t state;
    make_waiting_target(&state, "s-old", old_created);

    reset_fakes();
    session_doc_t docs[] = {{"s-new", new_created}};
    queue_sessions_docs(NULL, docs, 1);
    assert(!try_switch(&state, true, 5000));
    assert(!strcmp(state.target, "s-old"));
    assert(list_count == 0);

    state.offer_submitted = true;
    assert(!try_switch(&state, false, 5000));
    assert(!strcmp(state.target, "s-old"));
    assert(list_count == 0);
}

static void handled_and_target_watermarks_do_not_skip_newer_target(void)
{
    char handled_text[CREATED_AT_SIZE], between[CREATED_AT_SIZE];
    char old_created[CREATED_AT_SIZE], new_created[CREATED_AT_SIZE];
    format_utc_fraction(TEST_NOW - 100, ".000000000Z", handled_text,
                        sizeof(handled_text));
    format_utc_fraction(TEST_NOW - 50, ".000000000Z", between, sizeof(between));
    format_utc_fraction(TEST_NOW - 20, ".000000000Z", old_created,
                        sizeof(old_created));
    format_utc_fraction(TEST_NOW - 5, ".000000000Z", new_created,
                        sizeof(new_created));
    cloud_signaling_state_t state;
    make_waiting_target(&state, "s-old", old_created);
    state.handled_created = parse_ok(handled_text);
    state.handled_has_created = true;

    reset_fakes();
    session_doc_t docs[] = {
        {"s-handled", handled_text},
        {"s-between", between},
        {"s-old", old_created},
        {"s-new", new_created},
    };
    queue_sessions_docs(NULL, docs, sizeof(docs) / sizeof(docs[0]));
    assert(try_switch(&state, false, 5000));
    assert(!strcmp(state.target, "s-new"));
    assert_time(state.target_created, TEST_NOW - 5, 0);
    assert_time(state.handled_created, TEST_NOW - 20, 0);
}

static void stale_or_boundary_session_does_not_switch(void)
{
    char old_created[CREATED_AT_SIZE], boundary_created[CREATED_AT_SIZE];
    char just_over_created[CREATED_AT_SIZE];
    char too_far_future[CREATED_AT_SIZE];
    format_utc_fraction(TEST_NOW - 200, ".000000000Z", old_created,
                        sizeof(old_created));
    /* Exactly 300 seconds old is still fresh, but older than the target. */
    format_utc_fraction(TEST_NOW - 300, ".000000000Z", boundary_created,
                        sizeof(boundary_created));
    /* 1 ns over the 300s age limit: stale. */
    format_utc_fraction(TEST_NOW - 301, ".999999999Z", just_over_created,
                        sizeof(just_over_created));
    /* 1 ns over the 60s future skew limit: invalid. */
    format_utc_fraction(TEST_NOW + 60, ".000000001Z", too_far_future,
                        sizeof(too_far_future));
    cloud_signaling_state_t state;
    make_waiting_target(&state, "s-old", old_created);

    reset_fakes();
    session_doc_t docs[] = {
        {"s-boundary", boundary_created},
        {"s-stale", just_over_created},
        {"s-future", too_far_future},
    };
    queue_sessions_docs(NULL, docs, sizeof(docs) / sizeof(docs[0]));
    assert(!try_switch(&state, false, 5000));
    assert(!strcmp(state.target, "s-old"));
    assert_time(state.target_created, TEST_NOW - 200, 0);
    assert(state.target_since == 1000);
    assert(!state.handled_has_created);
}

static void discarding_target_resets_state_and_remembers_timestamp(void)
{
    cloud_signaling_state_t state = {0};
    snprintf(state.target, sizeof(state.target), "%s", "s-old");
    state.target_created = (rfc3339_time_t){TEST_NOW - 20, 123456789};
    state.target_has_created = true;
    state.handled_created = (rfc3339_time_t){TEST_NOW - 100, 5};
    state.handled_has_created = true;
    state.offer_submitted = true;
    state.answer_written = true;
    state.was_active = true;
    snprintf(state.write_session, sizeof(state.write_session), "%s", "s-old");
    state.target_since = 55;
    state.next_session_poll = 1000;
    state.next_signal_poll = 1200;
    state.next_answer_poll = 1300;
    state.write_sdp = malloc(8);
    assert(state.write_sdp);
    snprintf(state.write_sdp, 8, "%s", "v=0sdp");

    discard_target(&state, true);
    assert(!state.target[0]);
    assert(!state.target_has_created);
    assert(!state.offer_submitted);
    assert(!state.answer_written);
    assert(!state.was_active);
    assert(state.write_sdp == NULL);
    assert(!state.write_session[0]);
    assert(state.target_since == 0);
    assert(state.next_session_poll == 0);
    assert(state.next_session_recheck == 0);
    assert(state.next_signal_poll == 0);
    assert(state.next_answer_poll == 0);
    assert(state.handled_has_created);
    assert_time(state.handled_created, TEST_NOW - 20, 123456789);

    /* remember_handled=false keeps the previous watermark. */
    snprintf(state.target, sizeof(state.target), "%s", "s-other");
    state.target_created = (rfc3339_time_t){TEST_NOW - 5, 0};
    state.target_has_created = true;
    discard_target(&state, false);
    assert(!state.target[0]);
    assert_time(state.handled_created, TEST_NOW - 20, 123456789);
}

int main(void)
{
    rotated_event_access_reissues_without_refresh();
    unchanged_near_expiry_uses_refresh();
    unchanged_valid_token_is_used();
    firestore_auth_failure_reissues_and_retries(401);
    firestore_auth_failure_reissues_and_retries(403);
    firestore_auth_failure_retries_only_once();
    auth_recovery_cooldown_suppresses_repeated_reissue();
    write_answer_retries_the_same_request();
    write_answer_auth_cooldown_suppresses_repeated_reissue();
    timestamp_parser_accepts_and_rejects();
    fresh_requested_session_selects_newest();
    stale_requested_session_is_ignored();
    session_age_boundary_is_300_seconds();
    future_skew_and_invalid_timestamps_are_ignored();
    fractional_timestamps_choose_newest_and_filter_handled();
    handled_created_still_filters_fresh_sessions();
    session_poll_paginates_bounded_until_fresh();
    session_poll_chooses_newest_fresh_across_pages();
    session_poll_stops_on_repeated_page_token();
    waiting_target_switches_to_newer_fresh_session();
    waiting_target_ignores_same_or_older_session();
    active_or_submitted_target_is_not_switched();
    handled_and_target_watermarks_do_not_skip_newer_target();
    stale_or_boundary_session_does_not_switch();
    discarding_target_resets_state_and_remembers_timestamp();
    device_clock_skew_limitation_is_explicit();
    puts("cloud signaling token reissue, Firestore retry, and session freshness tests passed");
    return 0;
}
