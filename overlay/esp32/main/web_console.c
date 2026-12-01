// SPDX-License-Identifier: Apache-2.0
// Home-network web page: photos, a near-live view, presence and sensors, and
// detection results for the person-following simulation, and the light.
#include "web_console.h"

#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "config_store.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "grove_camera.h"
#include "mbedtls/base64.h"
#include "presence.h"
#include "sdkconfig.h"
#if CONFIG_HOMEHUB_DHT_SENSOR
#include "dht_sensor.h"
#endif
#if CONFIG_HOMEHUB_BOX3_LIGHT
#include "light.h"
#endif

#define KEY_PASSWORD "web_password"
#define USER "box3"
#define PASSWORD_MIN 8
#define PASSWORD_MAX 64
#define AUTH_HEADER_MAX 128

static const char *TAG = "link.web";
static httpd_handle_t s_server;
static atomic_bool s_photo_busy;

static const char PAGE[] =
"<!doctype html><html lang=en><head><meta charset=utf-8>"
"<meta name=viewport content=\"width=device-width,initial-scale=1\"><title>BOX-3</title>"
"<style>"
":root{--bg:#f4f5f7;--card:#fff;--ink:#16181d;--mute:#6b7280;--line:#e3e5ea;--brand:#2563eb;--ok:#15803d}"
"@media(prefers-color-scheme:dark){:root{--bg:#0f1115;--card:#181b21;--ink:#eceef2;--mute:#9aa1ad;"
"--line:#2a2f38;--brand:#4f86f7;--ok:#4ade80}}"
"*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--ink);"
"font:15px/1.45 system-ui,-apple-system,Segoe UI,sans-serif}"
"main{max-width:560px;margin:0 auto;padding:16px}h1{font-size:20px;margin:4px 0 14px}"
".card{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:14px;margin-bottom:12px}"
".who{font-size:18px;font-weight:600}.mute{color:var(--mute);font-size:13px}"
".dot{display:inline-block;width:9px;height:9px;border-radius:50%;margin-right:8px;background:var(--mute)}"
".here .dot{background:var(--ok)}"
"#view{width:100%;aspect-ratio:4/3;background:var(--line);border-radius:8px;display:flex;"
"align-items:center;justify-content:center;overflow:hidden;color:var(--mute)}"
"#view img{width:100%;height:100%;object-fit:cover}"
".row{display:flex;gap:8px;margin-top:10px;align-items:center;flex-wrap:wrap}"
"button{font:inherit;padding:9px 14px;border-radius:8px;border:1px solid var(--line);"
"background:var(--card);color:var(--ink);cursor:pointer}"
"button.on,button.primary{background:var(--brand);border-color:var(--brand);color:#fff}"
"button:disabled{opacity:.5}ul{list-style:none;margin:0;padding:0}"
"li{display:flex;justify-content:space-between;padding:7px 0;border-top:1px solid var(--line)}"
"li:first-child{border-top:0}.grid{display:flex;gap:24px}.big{font-size:22px;font-weight:600}"
"</style></head><body><main><h1>BOX-3</h1>"
"<div class=card id=presence><div class=who><span class=dot></span><span id=who>Checking…</span></div>"
"<div class=mute id=since></div></div>"
"<div class=card><div id=view>No photo yet</div><div class=row>"
"<button class=primary id=shot>Take photo</button><button id=live>Live</button>"
"<button id=save disabled>Download</button>"
"<span class=mute id=taken></span></div>"
"<div class=mute style=\"margin-top:8px\">Live takes one photo after another, every few seconds."
" While it runs, presence checks pause.</div></div>"
"<div class=card id=lightcard hidden><div class=row style=\"margin-top:0\">"
"<span class=who id=lighttxt style=\"flex:1\">Light</span><button id=light>Turn on</button></div></div>"
"<div class=card id=sensors hidden><div class=grid><div><div class=mute>Temperature</div>"
"<div class=big id=temp>–</div></div><div><div class=mute>Humidity</div>"
"<div class=big id=hum>–</div></div></div></div>"
"<div class=card><div class=mute style=\"margin-bottom:6px\">Recent</div><ul id=events>"
"<li class=mute>Nothing yet</li></ul></div></main><script>"
"const $=id=>document.getElementById(id);let live=false,busy=false,takenAt=0,lightOn=false;"
"const ago=s=>s<60?s+' s':s<3600?Math.round(s/60)+' min':Math.round(s/3600)+' h';"
"const at=s=>new Date(Date.now()-s*1000).toLocaleTimeString([],{hour:'2-digit',minute:'2-digit'});"
"async function status(){try{const r=await fetch('status');if(!r.ok)return;const d=await r.json();"
"const p=d.presence||{};$('presence').className='card'+(p.present?' here':'');"
"$('who').textContent=p.present==null?'Checking…':p.present?'Someone is here':'Nobody here';"
"$('since').textContent=(p.present&&p.arrived_s!=null?'Arrived '+ago(p.arrived_s)+' ago':"
"p.last_left_s!=null?'Left '+ago(p.last_left_s)+' ago':'')+' · camera '+p.camera;"
"const ev=p.events||[];$('events').innerHTML=ev.length?ev.map(e=>'<li><span>'+(e.event=='arrived'?"
"'Arrived':'Left')+'</span><span class=mute>'+at(e.s)+' · '+ago(e.s)+' ago</span></li>').join(''):"
"'<li class=mute>Nothing yet</li>';const s=d.sensors;if(s&&s.temperature){$('sensors').hidden=false;"
"$('temp').textContent=s.temperature.value+' °C';$('hum').textContent=s.humidity.value+' %';}"
"if(d.light){$('lightcard').hidden=false;lightOn=d.light.on;showLight();}}catch(e){}}"
"function showLight(){$('lighttxt').textContent=lightOn?'Light is on':'Light is off';"
"$('light').textContent=lightOn?'Turn off':'Turn on';$('light').classList.toggle('on',lightOn);}"
"$('light').onclick=async()=>{const b=$('light');b.disabled=true;try{const r=await fetch('light/'+"
"(lightOn?'off':'on'),{method:'POST',headers:{'X-BOX3':'1'}});if(r.ok){lightOn=(await r.json()).on;"
"showLight();}}catch(e){}b.disabled=false;};"
"async function shot(){if(busy)return;busy=true;$('shot').disabled=true;"
"try{const r=await fetch('photo.jpg?'+Date.now());if(!r.ok)throw new Error(await r.text());"
"const u=URL.createObjectURL(await r.blob());const img=new Image();img.src=u;img.onload=()=>{"
"const v=$('view');const old=v.querySelector('img');if(old)URL.revokeObjectURL(old.src);"
"v.replaceChildren(img);$('save').disabled=false;};takenAt=Date.now();}catch(e){$('taken').textContent=e.message;}"
"busy=false;$('shot').disabled=false;if(live)setTimeout(shot,300);}"
"$('save').onclick=()=>{const img=$('view').querySelector('img');if(!img)return;"
"const d=new Date(takenAt),p=n=>String(n).padStart(2,'0'),a=document.createElement('a');a.href=img.src;"
"a.download='box3-'+d.getFullYear()+'-'+p(d.getMonth()+1)+'-'+p(d.getDate())+'-'+p(d.getHours())"
"+p(d.getMinutes())+p(d.getSeconds())+'.jpg';document.body.appendChild(a);a.click();a.remove();};"
"$('shot').onclick=shot;$('live').onclick=()=>{live=!live;$('live').classList.toggle('on',live);"
"$('live').textContent=live?'Stop live':'Live';if(live)shot();};"
"setInterval(()=>{if(takenAt)$('taken').textContent='Taken '+ago(Math.round((Date.now()-takenAt)/1000))"
"+' ago';},1000);status();setInterval(status,3000);"
"</script></body></html>";

static bool password_valid(const char *password)
{
    size_t n = strlen(password);
    if (n < PASSWORD_MIN || n > PASSWORD_MAX) return false;
    for (size_t i = 0; i < n; i++) {
        if (password[i] < 0x21 || password[i] > 0x7e || password[i] == ':') return false;
    }
    return true;
}

static bool load_password(char *out, size_t size)
{
    return config_get_str(KEY_PASSWORD, out, size) && password_valid(out);
}

/* Constant time over the expected length, so timing does not reveal a prefix. */
static bool same(const char *a, size_t a_len, const char *b, size_t b_len)
{
    unsigned diff = a_len != b_len;
    for (size_t i = 0; i < b_len; i++) diff |= (unsigned)(i < a_len ? a[i] : 0) ^ (unsigned char)b[i];
    return diff == 0;
}

static bool authorized(httpd_req_t *req)
{
    char password[PASSWORD_MAX + 1], header[AUTH_HEADER_MAX], expected[sizeof(USER) + PASSWORD_MAX + 1];
    if (!load_password(password, sizeof(password))) return false;
    size_t len = httpd_req_get_hdr_value_len(req, "Authorization");
    if (len == 0 || len >= sizeof(header)
        || httpd_req_get_hdr_value_str(req, "Authorization", header, sizeof(header)) != ESP_OK
        || strncmp(header, "Basic ", 6) != 0) {
        return false;
    }
    unsigned char decoded[sizeof(expected)];
    size_t decoded_len = 0;
    if (mbedtls_base64_decode(decoded, sizeof(decoded), &decoded_len,
                              (const unsigned char *)header + 6, strlen(header + 6)) != 0) {
        return false;
    }
    int n = snprintf(expected, sizeof(expected), USER ":%s", password);
    return n > 0 && same((const char *)decoded, decoded_len, expected, (size_t)n);
}

static esp_err_t deny(httpd_req_t *req)
{
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"BOX-3\", charset=\"UTF-8\"");
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_send(req, "Sign in as box3 with the password set by >web_password", HTTPD_RESP_USE_STRLEN);
}

static void no_store(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
}

static esp_err_t page_handler(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    no_store(req);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, PAGE, sizeof(PAGE) - 1);
}

static esp_err_t status_handler(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    cJSON *root = cJSON_CreateObject();
    cJSON *presence = presence_status();
    if (root && presence) {
        cJSON_AddItemToObject(root, "presence", presence);
        presence = NULL;
    }
#if CONFIG_HOMEHUB_DHT_SENSOR
    cJSON *readings = root ? dht_sensor_command() : NULL;
    cJSON *payload = cJSON_DetachItemFromObject(readings, "payload");
    if (payload) cJSON_AddItemToObject(root, "sensors", payload);
    cJSON_Delete(readings);
#endif
#if CONFIG_HOMEHUB_BOX3_LIGHT
    cJSON *light = root ? cJSON_AddObjectToObject(root, "light") : NULL;
    if (light) cJSON_AddBoolToObject(light, "on", light_is_on());
#endif
    char *text = root ? cJSON_PrintUnformatted(root) : NULL;
    cJSON_Delete(presence);
    cJSON_Delete(root);
    no_store(req);
    if (!text) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_send(req, "out of memory", HTTPD_RESP_USE_STRLEN);
    }
    httpd_resp_set_type(req, "application/json");
    esp_err_t err = httpd_resp_send(req, text, HTTPD_RESP_USE_STRLEN);
    free(text);
    return err;
}

static esp_err_t unavailable(httpd_req_t *req, const char *message)
{
    no_store(req);
    httpd_resp_set_status(req, "503 Service Unavailable");
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_send(req, message, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t photo_handler(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    if (atomic_exchange(&s_photo_busy, true)) return unavailable(req, "A photo is already being taken");
    char *base64 = NULL;
    const char *error = NULL;
    esp_err_t err;
    if (!grove_camera_capture(&base64, &error)) {
        err = unavailable(req, error ? error : "The camera did not answer");
    } else {
        size_t len = strlen(base64), capacity = len / 4 * 3, size = 0;
        unsigned char *jpeg = heap_caps_malloc(capacity ? capacity : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!jpeg || mbedtls_base64_decode(jpeg, capacity, &size, (const unsigned char *)base64, len) != 0) {
            err = unavailable(req, "The photo could not be decoded");
        } else {
            no_store(req);
            httpd_resp_set_type(req, "image/jpeg");
            err = httpd_resp_send(req, (const char *)jpeg, (ssize_t)size);
        }
        free(jpeg);
        free(base64);
    }
    atomic_store(&s_photo_busy, false);
    return err;
}

/* One detection, results only, for simulation/bridge.py --box3: the same JSON
 * as the >camera_detect console reply. It waits for a presence check that is
 * using the camera rather than failing. */
static esp_err_t detect_handler(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    if (atomic_load(&s_photo_busy)) return unavailable(req, "A photo is being taken");
    const char *error = NULL;
    cJSON *payload = grove_camera_detect(&error);
    if (!payload) return unavailable(req, error ? error : "The camera did not answer");
    cJSON *root = cJSON_CreateObject();
    char *text = NULL;
    if (root && cJSON_AddTrueToObject(root, "ok")) {
        cJSON_AddItemToObject(root, "payload", payload);
        payload = NULL;
        text = cJSON_PrintUnformatted(root);
    }
    cJSON_Delete(payload);
    cJSON_Delete(root);
    if (!text) return unavailable(req, "out of memory");
    no_store(req);
    httpd_resp_set_type(req, "application/json");
    esp_err_t err = httpd_resp_send(req, text, HTTPD_RESP_USE_STRLEN);
    free(text);
    return err;
}

#if CONFIG_HOMEHUB_BOX3_LIGHT
/* POST /light/on and /light/off. A cross-site form cannot add a custom header,
 * so requiring X-BOX3 stops another page in a signed-in browser from switching
 * the light. */
static esp_err_t light_handler(httpd_req_t *req)
{
    if (!authorized(req)) return deny(req);
    no_store(req);
    if (httpd_req_get_hdr_value_len(req, "X-BOX3") == 0) {
        httpd_resp_set_status(req, "403 Forbidden");
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_send(req, "Send the X-BOX3 header to switch the light", HTTPD_RESP_USE_STRLEN);
    }
    if (!light_set(req->user_ctx != NULL)) return unavailable(req, "The light's GPIO could not be switched");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, light_is_on() ? "{\"on\":true}" : "{\"on\":false}", HTTPD_RESP_USE_STRLEN);
}
#endif

static bool start_server(void)
{
    if (s_server) return true;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 8192;
    config.task_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;   /* internal RAM is scarce */
    config.task_priority = 3;
    config.max_open_sockets = 3;
    config.max_uri_handlers = 6;
    config.lru_purge_enable = true;
    if (httpd_start(&s_server, &config) != ESP_OK) {
        s_server = NULL;
        ESP_LOGW(TAG, "could not start the web page");
        return false;
    }
    static const httpd_uri_t routes[] = {
        { .uri = "/", .method = HTTP_GET, .handler = page_handler },
        { .uri = "/status", .method = HTTP_GET, .handler = status_handler },
        { .uri = "/photo.jpg", .method = HTTP_GET, .handler = photo_handler },
        { .uri = "/detect", .method = HTTP_GET, .handler = detect_handler },
#if CONFIG_HOMEHUB_BOX3_LIGHT
        { .uri = "/light/on", .method = HTTP_POST, .handler = light_handler, .user_ctx = (void *)1 },
        { .uri = "/light/off", .method = HTTP_POST, .handler = light_handler, .user_ctx = NULL },
#endif
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        httpd_register_uri_handler(s_server, &routes[i]);
    }
    ESP_LOGI(TAG, "web page on port %d (user %s)", config.server_port, USER);
    return true;
}

static void stop_server(void)
{
    if (!s_server) return;
    httpd_stop(s_server);
    s_server = NULL;
    ESP_LOGI(TAG, "web page stopped");
}

void web_console_start(void)
{
    char password[PASSWORD_MAX + 1];
    if (load_password(password, sizeof(password))) start_server();
}

static void print_address(void)
{
    esp_netif_ip_info_t ip = {0};
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    bool has_ip = netif && esp_netif_get_ip_info(netif, &ip) == ESP_OK && ip.ip.addr;
    char address[24] = "";
    if (has_ip) {
        snprintf(address, sizeof(address), "%u.%u.%u.%u", (unsigned)(ip.ip.addr & 255),
                 (unsigned)(ip.ip.addr >> 8 & 255), (unsigned)(ip.ip.addr >> 16 & 255),
                 (unsigned)(ip.ip.addr >> 24 & 255));
    }
    printf("@web {\"running\":%s,\"url\":%s%s%s,\"user\":\"" USER "\"}\n", s_server ? "true" : "false",
           has_ip ? "\"http://" : "null", address, has_ip ? "/\"" : "");
}

bool web_console_console_command(const char *line)
{
    if (!strcmp(line, "web")) {
        print_address();
    } else if (!strncmp(line, "web_password=", 13)) {
        const char *password = line + 13;
        if (!*password) {
            config_erase_key(KEY_PASSWORD);
            stop_server();
            printf("@web {\"ok\":true,\"message\":\"password cleared; the web page is off\"}\n");
        } else if (!password_valid(password)) {
            printf("@web {\"ok\":false,\"message\":\"use 8-64 printable characters without spaces or ':'\"}\n");
        } else if (!config_set_str(KEY_PASSWORD, password)) {
            printf("@web {\"ok\":false,\"message\":\"could not save the password\"}\n");
        } else {
            bool running = start_server();
            printf("@web {\"ok\":%s,\"message\":\"%s\"}\n", running ? "true" : "false",
                   running ? "password saved; the web page is on" : "password saved; the web page did not start");
            print_address();
        }
    } else {
        return false;
    }
    fflush(stdout);
    return true;
}
