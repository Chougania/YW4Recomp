/* Yo-Kai World Online client: loopback-only prototype transport.
 * No game/render thread performs network I/O. Credentials and bearer token stay in memory.
 * Remote HTTP/WS is rejected until certificate-verified TLS is integrated.
 */
#include "ywo_client.h"
#include "host.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET YSocket;
#define Y_INVALID INVALID_SOCKET
#define y_close closesocket
#define y_send(s,p,n) send((s),(const char *)(p),(int)(n),0)
#define y_recv(s,p,n) recv((s),(char *)(p),(int)(n),0)
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netdb.h>
#include <unistd.h>
#include <errno.h>
typedef int YSocket;
#define Y_INVALID (-1)
#define y_close close
#define y_send(s,p,n) send((s),(p),(n),MSG_NOSIGNAL)
#define y_recv(s,p,n) recv((s),(p),(n),0)
#endif

#define YWO_HOST "127.0.0.1"
#define YWO_PORT "8080"
#define YWO_MAX_HTTP (64 * 1024)
#define YWO_MAX_FRAME (64 * 1024)
#define YWO_MAX_PLAYERS 32

static HostLock state_lock = HOST_LOCK_INIT;
static int is_connected, should_stop, player_count, worker_active;
static char current_user[32], state_text[160] = "Not connected";
static char session_token[256];
static YSocket active_socket = Y_INVALID;
static char pending_user[32], pending_password[129];
static char own_player_id[64];
static char player_ids[YWO_MAX_PLAYERS][64], player_names[YWO_MAX_PLAYERS][32];
static uint8_t ws_initial[4096];
static size_t ws_initial_len, ws_initial_pos;
static HostLock ws_send_lock = HOST_LOCK_INIT;

static void set_status(const char *s) {
    host_lock(&state_lock);
    snprintf(state_text, sizeof state_text, "%s", s ? s : "");
    host_unlock(&state_lock);
}
static int stopping(void) {
    return __atomic_load_n(&should_stop, __ATOMIC_ACQUIRE);
}
static int send_all(YSocket s, const void *data, size_t n) {
    const char *p = data;
    while (n) {
        int k = y_send(s, p, n);
        if (k <= 0) return -1;
        p += k; n -= (size_t)k;
    }
    return 0;
}
static int recv_all(YSocket s, void *data, size_t n) {
    char *p = data;
    while (n) {
        int k = y_recv(s, p, n);
        if (k <= 0) return -1;
        p += k; n -= (size_t)k;
    }
    return 0;
}
static YSocket connect_loopback(void) {
#ifdef _WIN32
    static int wsa_started;
    if (!__atomic_exchange_n(&wsa_started, 1, __ATOMIC_ACQ_REL)) {
        WSADATA w;
        if (WSAStartup(MAKEWORD(2, 2), &w)) return Y_INVALID;
    }
#endif
    struct addrinfo hints = {0}, *res = NULL;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(YWO_HOST, YWO_PORT, &hints, &res)) return Y_INVALID;
    YSocket s = Y_INVALID;
    for (struct addrinfo *a = res; a; a = a->ai_next) {
        s = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (s == Y_INVALID) continue;
        if (!connect(s, a->ai_addr, (int)a->ai_addrlen)) break;
        y_close(s); s = Y_INVALID;
    }
    freeaddrinfo(res);
    return s;
}
static int read_http(YSocket s, char *out, size_t cap) {
    size_t n = 0;
    while (n + 1 < cap) {
        int k = y_recv(s, out + n, cap - n - 1);
        if (k <= 0) return -1;
        n += (size_t)k; out[n] = 0;
        char *end = strstr(out, "\r\n\r\n");
        if (end) {
            char *cl = strstr(out, "Content-Length:");
            if (!cl) cl = strstr(out, "content-length:");
            size_t body = n - (size_t)(end + 4 - out);
            if (!cl) return (int)n;
            long want = strtol(cl + 15, NULL, 10);
            if (want >= 0 && body >= (size_t)want) return (int)n;
        }
    }
    return -1;
}
static int json_string(const char *json, const char *key, char *out, size_t cap) {
    char needle[64];
    snprintf(needle, sizeof needle, "\"%s\":\"", key);
    const char *p = strstr(json, needle);
    if (!p) return -1;
    p += strlen(needle);
    size_t n = 0;
    while (*p && *p != '"' && n + 1 < cap) {
        if (*p == '\\' && p[1]) p++;
        out[n++] = *p++;
    }
    out[n] = 0;
    return *p == '"' ? 0 : -1;
}
static int http_login(const char *username, const char *password, char *token, size_t token_cap) {
    YSocket s = connect_loopback();
    if (s == Y_INVALID) return -1;
    char body[1024], req[1400], response[YWO_MAX_HTTP];
    size_t bp = 0;
    const char *fields[2] = {username, password};
    const char *names[2] = {"username", "password"};
    for (int f = 0; f < 2; f++) {
        int k = snprintf(body + bp, sizeof body - bp, "%s\"%s\":\"", f ? "," : "{", names[f]);
        if (k < 0 || (size_t)k >= sizeof body - bp) { y_close(s); return -1; }
        bp += (size_t)k;
        for (const unsigned char *p = (const unsigned char *)fields[f]; *p; p++) {
            char esc[7]; const char *v = (const char *)p; size_t n = 1;
            if (*p == '"' || *p == '\\') { esc[0] = '\\'; esc[1] = (char)*p; n = 2; v = esc; }
            else if (*p < 0x20) { snprintf(esc, sizeof esc, "\\u%04x", *p); n = 6; v = esc; }
            if (bp + n + 4 >= sizeof body) { y_close(s); return -1; }
            memcpy(body + bp, v, n); bp += n;
        }
        body[bp++] = '"';
    }
    body[bp++] = '}'; body[bp] = 0;
    int bn = (int)bp;
    int rn = snprintf(req, sizeof req,
        "POST /api/v1/auth/login HTTP/1.1\r\nHost: 127.0.0.1:8080\r\n"
        "Content-Type: application/json\r\nConnection: close\r\nContent-Length: %d\r\n\r\n%s", bn, body);
    memset(body, 0, sizeof body);
    int ok = rn > 0 && (size_t)rn < sizeof req && !send_all(s, req, (size_t)rn);
    memset(req, 0, sizeof req);
    int got = ok ? read_http(s, response, sizeof response) : -1;
    y_close(s);
    if (got < 0 || !strstr(response, " 200 ")) {
        if (got > 0) {
            char *e = strstr(response, "\r\n\r\n");
            if (e) { char err[120]; if (!json_string(e + 4, "error", err, sizeof err)) set_status(err); }
        }
        memset(response, 0, sizeof response);
        return -1;
    }
    char *payload = strstr(response, "\r\n\r\n");
    int result = payload && !json_string(payload + 4, "token", token, token_cap) ? 0 : -1;
    memset(response, 0, sizeof response);
    return result;
}
static YSocket websocket_connect(const char *token) {
    YSocket s = connect_loopback();
    if (s == Y_INVALID) return Y_INVALID;
    char req[1024], response[4096];
    int n = snprintf(req, sizeof req,
        "GET /api/v1/world/ws HTTP/1.1\r\nHost: 127.0.0.1:8080\r\n"
        "Upgrade: websocket\r\nConnection: Upgrade\r\n"
        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
        "Sec-WebSocket-Version: 13\r\nAuthorization: Bearer %s\r\n\r\n", token);
    if (n <= 0 || (size_t)n >= sizeof req || send_all(s, req, (size_t)n)) { y_close(s); return Y_INVALID; }
    memset(req, 0, sizeof req);
    int got = 0;
    while (got < (int)sizeof response - 1) {
        int k = y_recv(s, response + got, (int)sizeof response - got - 1);
        if (k <= 0) { y_close(s); return Y_INVALID; }
        got += k; response[got] = 0;
        if (strstr(response, "\r\n\r\n")) break;
    }
    char *hend = strstr(response, "\r\n\r\n");
    int ok = strstr(response, " 101 ") != NULL && hend != NULL;
    ws_initial_len = ws_initial_pos = 0;
    if (ok) {
        size_t extra = (size_t)(got - (int)(hend + 4 - response));
        if (extra <= sizeof ws_initial) { memcpy(ws_initial, hend + 4, extra); ws_initial_len = extra; }
        else ok = 0;
    }
    memset(response, 0, sizeof response);
    if (!ok) { y_close(s); return Y_INVALID; }
    return s;
}
static int ws_send_text(YSocket s, const char *text) {
    size_t n = strlen(text);
    if (n > 125) return -1;
    uint8_t frame[2 + 4 + 125], mask[4];
    uint32_t seed = (uint32_t)host_now_ns() ^ (uint32_t)(uintptr_t)s;
    for (int i = 0; i < 4; i++) { seed = seed * 1664525u + 1013904223u; mask[i] = (uint8_t)(seed >> 24); }
    frame[0] = 0x81; frame[1] = (uint8_t)(0x80 | n);
    memcpy(frame + 2, mask, 4);
    for (size_t i = 0; i < n; i++) frame[6 + i] = (uint8_t)text[i] ^ mask[i & 3];
    host_lock(&ws_send_lock);
    int result = send_all(s, frame, 6 + n);
    host_unlock(&ws_send_lock);
    return result;
}
static int ws_recv_all(YSocket s, void *data, size_t n) {
    uint8_t *p = data;
    if (ws_initial_pos < ws_initial_len) {
        size_t take = ws_initial_len - ws_initial_pos;
        if (take > n) take = n;
        memcpy(p, ws_initial + ws_initial_pos, take);
        ws_initial_pos += take; p += take; n -= take;
    }
    return n ? recv_all(s, p, n) : 0;
}
static int ws_read_text(YSocket s, char *out, size_t cap) {
    uint8_t h[2];
    if (ws_recv_all(s, h, 2)) return -1;
    uint64_t n = h[1] & 0x7f;
    if (n == 126) { uint8_t b[2]; if (ws_recv_all(s,b,2)) return -1; n = ((uint64_t)b[0]<<8)|b[1]; }
    else if (n == 127) { uint8_t b[8]; if (ws_recv_all(s,b,8)) return -1; n=0; for(int i=0;i<8;i++) n=(n<<8)|b[i]; }
    if (n >= cap || n > YWO_MAX_FRAME) return -1;
    uint8_t mask[4];
    if ((h[1] & 0x80) && ws_recv_all(s, mask, 4)) return -1;
    if (ws_recv_all(s, out, (size_t)n)) return -1;
    if (h[1] & 0x80) for (size_t i=0;i<(size_t)n;i++) out[i] ^= mask[i&3];
    out[n] = 0;
    if ((h[0] & 0x0f) == 8) return -1;
    if ((h[0] & 0x0f) == 9) { /* pong the server's ping */ ws_send_text(s, "{\"type\":\"pong\"}"); return 0; }
    return (h[0] & 0x0f) == 1 ? (int)n : 0;
}
static void roster_add_locked(const char *id, const char *name) {
    for (int i = 0; i < YWO_MAX_PLAYERS; i++) {
        if (player_ids[i][0] && !strcmp(player_ids[i], id)) {
            snprintf(player_names[i], sizeof player_names[i], "%s", name);
            return;
        }
    }
    for (int i = 0; i < YWO_MAX_PLAYERS; i++) if (!player_ids[i][0]) {
        snprintf(player_ids[i], sizeof player_ids[i], "%s", id);
        snprintf(player_names[i], sizeof player_names[i], "%s", name);
        return;
    }
}
static void roster_remove_locked(const char *id) {
    for (int i = 0; i < YWO_MAX_PLAYERS; i++) if (player_ids[i][0] && !strcmp(player_ids[i], id)) {
        player_ids[i][0] = 0; player_names[i][0] = 0; return;
    }
}
static void consume_event(const char *json) {
    if (strstr(json, "\"type\":\"welcome\"")) {
        int count = 0;
        json_string(json, "player_id", own_player_id, sizeof own_player_id);
        const char *p = strstr(json, "\"players\":[");
        host_lock(&state_lock);
        memset(player_ids, 0, sizeof player_ids);
        memset(player_names, 0, sizeof player_names);
        if (p) {
            while ((p = strstr(p, "\"player_id\":\"")) != NULL) {
                char id[64], name[32];
                if (json_string(p, "player_id", id, sizeof id) || json_string(p, "username", name, sizeof name)) break;
                roster_add_locked(id, name);
                count++;
                p += 13;
            }
        }
        roster_add_locked(own_player_id, current_user);
        player_count = count + 1; is_connected = 1;
        snprintf(state_text, sizeof state_text, "Connected to Sakura Ordinary Street");
        host_unlock(&state_lock);
    } else if (strstr(json, "\"type\":\"player_joined\"")) {
        char joined_id[64], joined_name[32];
        if (!json_string(json, "player_id", joined_id, sizeof joined_id) &&
            strcmp(joined_id, own_player_id) &&
            !json_string(json, "username", joined_name, sizeof joined_name)) {
            host_lock(&state_lock);
            roster_add_locked(joined_id, joined_name);
            player_count = 0;
            for (int i = 0; i < YWO_MAX_PLAYERS; i++) if (player_ids[i][0]) player_count++;
            host_unlock(&state_lock);
        }
    } else if (strstr(json, "\"type\":\"player_left\"")) {
        char left_id[64];
        if (!json_string(json, "player_id", left_id, sizeof left_id)) {
            host_lock(&state_lock);
            roster_remove_locked(left_id);
            player_count = 0;
            for (int i = 0; i < YWO_MAX_PLAYERS; i++) if (player_ids[i][0]) player_count++;
            host_unlock(&state_lock);
        }
    } else if (strstr(json, "\"type\":\"error\"")) {
        char e[120]; if (!json_string(json, "message", e, sizeof e)) set_status(e);
    }
}
static void ywo_worker(void *unused) {
    (void)unused;
    char username[32], password[129], token[256], msg[4096];
    host_lock(&state_lock);
    snprintf(username, sizeof username, "%s", pending_user);
    snprintf(password, sizeof password, "%s", pending_password);
    memset(pending_password, 0, sizeof pending_password);
    worker_active = 1; is_connected = 0; player_count = 0;
    memset(player_ids, 0, sizeof player_ids); memset(player_names, 0, sizeof player_names);
    host_unlock(&state_lock);
    set_status("Signing in...");
    if (http_login(username, password, token, sizeof token)) {
        if (!stopping()) set_status("Sign-in failed. Check the account and local server.");
        goto done;
    }
    memset(password, 0, sizeof password);
    if (stopping()) goto revoke;
    host_lock(&state_lock);
    snprintf(current_user, sizeof current_user, "%s", username);
    snprintf(session_token, sizeof session_token, "%s", token);
    host_unlock(&state_lock);
    set_status("Opening world connection...");
    {
        YSocket s = websocket_connect(token);
        if (s == Y_INVALID) { set_status("Login succeeded, but the world connection failed."); goto revoke; }
        host_lock(&state_lock); active_socket = s; host_unlock(&state_lock);
        set_status("Waiting for world...");
        while (!stopping()) {
            int n = ws_read_text(s, msg, sizeof msg);
            if (n > 0) consume_event(msg);
            else if (n < 0) break;
            else host_sleep_ns(10000000);
        }
        y_close(s);
        host_lock(&state_lock);
        active_socket = Y_INVALID; is_connected = 0; player_count = 0;
        memset(player_ids, 0, sizeof player_ids); memset(player_names, 0, sizeof player_names);
        host_unlock(&state_lock);
        set_status(stopping() ? "Disconnected" : "Connection lost");
    }
revoke:
    /* Revoke the session on the local server. */
    {
        YSocket s = connect_loopback();
        if (s != Y_INVALID) {
            char req[640], response[1024];
            int n = snprintf(req, sizeof req,
                "POST /api/v1/auth/logout HTTP/1.1\r\nHost: 127.0.0.1:8080\r\n"
                "Authorization: Bearer %s\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", token);
            if (n > 0 && (size_t)n < sizeof req) { send_all(s, req, (size_t)n); (void)read_http(s, response, sizeof response); }
            y_close(s);
        }
    }
    memset(token, 0, sizeof token);
    host_lock(&state_lock); memset(session_token,0,sizeof session_token); current_user[0]=0; host_unlock(&state_lock);
done:
    memset(username, 0, sizeof username);
    memset(password, 0, sizeof password);
    memset(token, 0, sizeof token);
    host_lock(&state_lock); worker_active = 0; active_socket = Y_INVALID; is_connected = 0; host_unlock(&state_lock);
    if (stopping()) set_status("Disconnected");
}
void ywo_client_connect(const char *username, const char *password) {
    if (!username || !password || strlen(username) < 3 || strlen(username) > 24 ||
        strlen(password) < 12 || strlen(password) > 128) {
        set_status("Username or password length is invalid.");
        return;
    }
    host_lock(&state_lock);
    if (worker_active) { host_unlock(&state_lock); set_status("A connection is already running."); return; }
    snprintf(pending_user, sizeof pending_user, "%s", username);
    snprintf(pending_password, sizeof pending_password, "%s", password);
    __atomic_store_n(&should_stop, 0, __ATOMIC_RELEASE);
    worker_active = 1;
    host_unlock(&state_lock);
    if (host_thread_start(ywo_worker, NULL, 1 << 16)) {
        host_lock(&state_lock); worker_active = 0; memset(pending_password, 0, sizeof pending_password); host_unlock(&state_lock);
        set_status("Could not start the network thread.");
    }
}
void ywo_client_disconnect(void) {
    __atomic_store_n(&should_stop, 1, __ATOMIC_RELEASE);
    host_lock(&state_lock);
    YSocket s = active_socket;
    host_unlock(&state_lock);
    if (s != Y_INVALID) {
#ifdef _WIN32
        shutdown(s, SD_BOTH);
#else
        shutdown(s, SHUT_RDWR);
#endif
    }
}
void ywo_client_move(float x, float y, float z) {
    if (!isfinite(x) || !isfinite(y) || !isfinite(z)) return;
    char msg[128];
    snprintf(msg, sizeof msg, "{\"type\":\"move\",\"x\":%.3f,\"y\":%.3f,\"z\":%.3f}", x, y, z);
    host_lock(&state_lock); YSocket s = active_socket; int ok = is_connected; host_unlock(&state_lock);
    if (ok && s != Y_INVALID) (void)ws_send_text(s, msg);
}
int ywo_client_connected(void) { host_lock(&state_lock); int v=is_connected; host_unlock(&state_lock); return v; }
int ywo_client_player_count(void) { host_lock(&state_lock); int v=player_count; host_unlock(&state_lock); return v; }
void ywo_client_status(char *out, size_t n) { if (!out || !n) return; host_lock(&state_lock); snprintf(out,n,"%s",state_text); host_unlock(&state_lock); }
void ywo_client_username(char *out, size_t n) { if (!out || !n) return; host_lock(&state_lock); snprintf(out,n,"%s",current_user); host_unlock(&state_lock); }
void ywo_client_roster(char *out, size_t n) {
    if (!out || !n) return;
    out[0] = 0;
    host_lock(&state_lock);
    size_t used = 0;
    for (int i = 0; i < YWO_MAX_PLAYERS; i++) if (player_names[i][0]) {
        int k = snprintf(out + used, n - used, "%s%s", used ? ", " : "", player_names[i]);
        if (k < 0 || (size_t)k >= n - used) break;
        used += (size_t)k;
    }
    host_unlock(&state_lock);
}
