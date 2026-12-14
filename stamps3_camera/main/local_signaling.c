#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "diag.h"
#include "local_signaling.h"
#include "webrtc.h"

#define OFFER_MAX 8192
#define ANSWER_WAIT_MS 10000

static const char *TAG = "local_signaling";

static esp_err_t post_offer(httpd_req_t *req)
{
    if (req->content_len == 0 || req->content_len > OFFER_MAX)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "offer size");
    char *offer = malloc(req->content_len + 1);
    if (!offer) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory");
    size_t got = 0;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, offer + got, req->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0) { free(offer); return ESP_FAIL; }
        got += n;
    }
    offer[got] = 0;
    bool queued = webrtc_submit_offer(offer, "local");
    free(offer);
    if (!queued) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "offer rejected");
    char *answer = NULL;
    char session[64];
    for (int waited = 0; waited < ANSWER_WAIT_MS; waited += 50) {
        if (webrtc_take_answer(&answer, session, sizeof(session))) break;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    if (!answer) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no answer");
    httpd_resp_set_type(req, "application/sdp");
    esp_err_t err = httpd_resp_sendstr(req, answer);
    free(answer);
    return err;
}

static esp_err_t get_diag(httpd_req_t *req)
{
    char report[DIAG_REPORT_MAX];
    diag_report(report, sizeof(report));
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_set_hdr(req, "Connection", "close");
    return httpd_resp_sendstr(req, report);
}

void local_signaling_start(void)
{
    httpd_handle_t server = NULL;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 6144;
    ESP_ERROR_CHECK(httpd_start(&server, &config));
    const httpd_uri_t offer = {.uri = "/offer", .method = HTTP_POST, .handler = post_offer};
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &offer));
    const httpd_uri_t diag = {.uri = "/diag", .method = HTTP_GET, .handler = get_diag};
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &diag));
    ESP_LOGW(TAG, "POST an SDP offer to http://<device>/offer");
}
