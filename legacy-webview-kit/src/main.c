/*
 * graphix — Silent Background Offline HTTP Server Daemon (ps5-payload-sdk)
 * Serves /data/homebrew/GRFX00001/app0/ on http://127.0.0.1:3738/ (fallback :3739)
 * Exposes /api/fonts, /api/dirs, /api/mkdir, and streaming H.264 /api/export/ endpoints.
 * Opened natively from the PS5 Home Screen via deeplinkUri (Title ID: GRFX00001).
 */

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include "mp4_encoder.h"

#define GRAPHIX_PORT 3738
#define GRAPHIX_FALLBACK_PORT 3739
#define MAX_FONT_ENTRIES 256
#define MAX_DIR_ENTRIES 256
#define JSON_HEAP_BUF_SIZE 65536
#define MAX_POST_BODY_SIZE (16 * 1024 * 1024)

typedef struct {
  const char *id;
  const char *dir;
  int priority;
} font_source_t;

typedef struct {
  const char *source;
  int priority;
  char name[256];
  long long size;
} font_entry_t;

typedef struct {
  char name[256];
  long long size;
} dir_file_entry_t;

typedef struct {
  const char *path;
  const char *label;
} dir_shortcut_t;

static const font_source_t g_font_sources[] = {
  { "app",    "/data/homebrew/GRFX00001/fonts", 0 },
  { "data",   "/data/fonts",                    1 },
  { "usb",    "/mnt/usb0/fonts",                2 },
  { "system", "/preinst/common/font",           3 },
  { NULL,     NULL,                             99 }
};

static const dir_shortcut_t g_dir_shortcuts[] = {
  { "/data/LiveShell/video",             "LiveShell Videos" },
  { "/data/homebrew/GRFX00001/exports",  "graphix Exports" },
  { "/data/prospero-themes",             "Prospero Themes" },
  { "/data",                             "/data" },
  { "/mnt/usb0",                         "USB 0" },
  { "/mnt/usb0/liveshell",               "USB 0 LiveShell" },
  { "/mnt/usb1",                         "USB 1" },
  { NULL, NULL }
};

static volatile sig_atomic_t g_running = 1;
static int g_listen_fd = -1;
static char g_web_root[512] = "/data/homebrew/GRFX00001/app0";

static pthread_mutex_t g_export_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_log_mutex = PTHREAD_MUTEX_INITIALIZER;
static mp4_enc_session_t *g_export_sess = NULL;

static void log_export_event(bool reset_file, const char *fmt, ...) {
  pthread_mutex_lock(&g_log_mutex);
  FILE *fp = fopen("/data/homebrew/GRFX00001/last_export.log", reset_file ? "wb" : "ab");
  if (fp) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(fp, fmt, ap);
    va_end(ap);
    fputc('\n', fp);
    fclose(fp);
  }
  pthread_mutex_unlock(&g_log_mutex);
}

static void handle_signal(int sig) {
  (void)sig;
  g_running = 0;
  if (g_listen_fd >= 0) {
    shutdown(g_listen_fd, SHUT_RDWR);
    close(g_listen_fd);
    g_listen_fd = -1;
  }
}

static bool file_exists(const char *path) {
  struct stat st;
  return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static bool dir_exists(const char *path) {
  struct stat st;
  return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static void detect_web_root(void) {
  const char *candidates[] = {
    "/data/homebrew/GRFX00001/app0",
    "/data/homebrew/graphix/app0",
    "/mnt/usb0/homebrew/GRFX00001/app0",
    NULL
  };

  for (int i = 0; candidates[i] != NULL; i++) {
    char probe[600];
    snprintf(probe, sizeof(probe), "%s/index.html", candidates[i]);
    if (file_exists(probe)) {
      snprintf(g_web_root, sizeof(g_web_root), "%s", candidates[i]);
      return;
    }
  }
}

static int ascii_strcasecmp(const char *a, const char *b) {
  while (*a && *b) {
    int ca = tolower((unsigned char)*a);
    int cb = tolower((unsigned char)*b);
    if (ca != cb) return ca - cb;
    a++;
    b++;
  }
  return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static int ascii_strncasecmp(const char *a, const char *b, size_t n) {
  for (size_t i = 0; i < n; i++) {
    int ca = tolower((unsigned char)a[i]);
    int cb = tolower((unsigned char)b[i]);
    if (ca != cb) return ca - cb;
    if (ca == 0) return 0;
  }
  return 0;
}

static bool ends_with_ci(const char *str, const char *suffix) {
  size_t slen = strlen(str);
  size_t xlen = strlen(suffix);
  if (slen < xlen) return false;
  return ascii_strcasecmp(str + slen - xlen, suffix) == 0;
}

static const char *get_mime_type(const char *path) {
  const char *ext = strrchr(path, '.');
  if (!ext) return "application/octet-stream";
  if (ascii_strcasecmp(ext, ".html") == 0 || ascii_strcasecmp(ext, ".htm") == 0) return "text/html; charset=utf-8";
  if (ascii_strcasecmp(ext, ".js") == 0)   return "application/javascript; charset=utf-8";
  if (ascii_strcasecmp(ext, ".css") == 0)  return "text/css; charset=utf-8";
  if (ascii_strcasecmp(ext, ".json") == 0) return "application/json; charset=utf-8";
  if (ascii_strcasecmp(ext, ".png") == 0)  return "image/png";
  if (ascii_strcasecmp(ext, ".jpg") == 0 || ascii_strcasecmp(ext, ".jpeg") == 0) return "image/jpeg";
  if (ascii_strcasecmp(ext, ".woff2") == 0) return "font/woff2";
  if (ascii_strcasecmp(ext, ".woff") == 0)  return "font/woff";
  if (ascii_strcasecmp(ext, ".ttf") == 0)   return "font/ttf";
  if (ascii_strcasecmp(ext, ".otf") == 0)   return "font/otf";
  if (ascii_strcasecmp(ext, ".svg") == 0)   return "image/svg+xml";
  if (ascii_strcasecmp(ext, ".mp4") == 0)   return "video/mp4";
  if (ascii_strcasecmp(ext, ".mp3") == 0)   return "audio/mpeg";
  return "application/octet-stream";
}

static bool has_supported_font_ext(const char *name) {
  const char *ext = strrchr(name, '.');
  if (!ext) return false;
  return ascii_strcasecmp(ext, ".ttf") == 0 ||
         ascii_strcasecmp(ext, ".otf") == 0 ||
         ascii_strcasecmp(ext, ".woff") == 0;
}

static int hex_val(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static bool url_decode(const char *src, char *dst, size_t dst_size) {
  if (!src || !dst || dst_size == 0) return false;
  size_t di = 0;
  for (size_t si = 0; src[si] != '\0'; si++) {
    if (di + 1 >= dst_size) return false;
    if (src[si] == '%') {
      int hi = hex_val(src[si + 1]);
      int lo = (hi >= 0) ? hex_val(src[si + 2]) : -1;
      if (hi < 0 || lo < 0) return false;
      unsigned char decoded = (unsigned char)((hi << 4) | lo);
      if (decoded == 0) return false;
      dst[di++] = (char)decoded;
      si += 2;
    } else if (src[si] == '+') {
      dst[di++] = ' ';
    } else {
      dst[di++] = src[si];
    }
  }
  dst[di] = '\0';
  return true;
}

static bool is_safe_filename(const char *name) {
  if (!name || name[0] == '\0' || name[0] == '.') return false;
  if (strstr(name, "..") != NULL) return false;
  for (const unsigned char *p = (const unsigned char *)name; *p != '\0'; p++) {
    if (*p < 0x20 || *p == '/' || *p == '\\') return false;
  }
  return true;
}

static bool is_safe_abs_dir(const char *src_path, char *norm_out, size_t norm_cap) {
  if (!src_path || src_path[0] != '/') return false;
  size_t len = strlen(src_path);
  if (len == 0 || len >= norm_cap || len >= 512) return false;

  for (size_t i = 0; i < len; i++) {
    unsigned char ch = (unsigned char)src_path[i];
    if (ch < 0x20 || ch == '\\') return false;
  }

  /* Reject any ".." path segment */
  const char *p = src_path;
  while (*p) {
    while (*p == '/') p++;
    if (*p == '\0') break;
    const char *seg_start = p;
    while (*p && *p != '/') p++;
    size_t seg_len = (size_t)(p - seg_start);
    if (seg_len == 2 && seg_start[0] == '.' && seg_start[1] == '.') return false;
    if (seg_len == 1 && seg_start[0] == '.') return false;
  }

  snprintf(norm_out, norm_cap, "%s", src_path);
  size_t out_len = strlen(norm_out);
  while (out_len > 1 && norm_out[out_len - 1] == '/') {
    norm_out[--out_len] = '\0';
  }
  return true;
}

static bool get_query_param(const char *query, const char *key, char *out, size_t out_size) {
  if (!out || out_size == 0) return false;
  out[0] = '\0';
  if (!query || !key || query[0] == '\0') return false;

  size_t key_len = strlen(key);
  const char *p = query;
  while (*p) {
    const char *amp = strchr(p, '&');
    size_t pair_len = amp ? (size_t)(amp - p) : strlen(p);
    const char *eq = (const char *)memchr(p, '=', pair_len);
    if (eq && (size_t)(eq - p) == key_len && strncmp(p, key, key_len) == 0) {
      size_t val_len = pair_len - key_len - 1;
      char raw_val[1024];
      if (val_len >= sizeof(raw_val)) val_len = sizeof(raw_val) - 1;
      memcpy(raw_val, eq + 1, val_len);
      raw_val[val_len] = '\0';
      return url_decode(raw_val, out, out_size);
    }
    if (!amp) break;
    p = amp + 1;
  }
  return false;
}

static size_t append_json_escaped(char *dst, size_t pos, size_t cap, const char *s) {
  if (!s) return pos;
  for (const unsigned char *p = (const unsigned char *)s; *p != '\0'; p++) {
    if (pos + 8 >= cap) break;
    if (*p == '"' || *p == '\\') {
      dst[pos++] = '\\';
      dst[pos++] = (char)*p;
    } else if (*p >= 0x20) {
      dst[pos++] = (char)*p;
    }
  }
  return pos;
}

static void send_all(int fd, const void *buf, size_t len) {
  const char *p = (const char *)buf;
  while (len > 0) {
    ssize_t n = send(fd, p, len, 0);
    if (n <= 0) {
      if (n < 0 && errno == EINTR) continue;
      break;
    }
    p += n;
    len -= (size_t)n;
  }
}

static void send_404(int fd) {
  const char *resp =
    "HTTP/1.1 404 Not Found\r\n"
    "Content-Type: text/plain\r\n"
    "Access-Control-Allow-Origin: *\r\n"
    "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
    "Content-Length: 9\r\n"
    "Connection: close\r\n\r\n"
    "Not Found";
  send_all(fd, resp, strlen(resp));
}

static void send_204_options(int fd) {
  const char *resp =
    "HTTP/1.1 204 No Content\r\n"
    "Access-Control-Allow-Origin: *\r\n"
    "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
    "Access-Control-Allow-Headers: Content-Type\r\n"
    "Access-Control-Max-Age: 86400\r\n"
    "Content-Length: 0\r\n"
    "Connection: close\r\n\r\n";
  send_all(fd, resp, strlen(resp));
}

static void send_json_status(int fd, int status_code, const char *status_text, const char *json, size_t len) {
  char header[512];
  int hlen = snprintf(
    header, sizeof(header),
    "HTTP/1.1 %d %s\r\n"
    "Content-Type: application/json; charset=utf-8\r\n"
    "Access-Control-Allow-Origin: *\r\n"
    "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
    "Cache-Control: no-cache\r\n"
    "Content-Length: %zu\r\n"
    "Connection: close\r\n\r\n",
    status_code, status_text, len
  );
  send_all(fd, header, (size_t)hlen);
  send_all(fd, json, len);
}

static void send_json(int fd, const char *json, size_t len) {
  send_json_status(fd, 200, "OK", json, len);
}

static void send_json_error(int fd, int status_code, const char *status_text, const char *msg) {
  char buf[768];
  size_t pos = 0;
  pos += (size_t)snprintf(buf + pos, sizeof(buf) - pos, "{\"ok\":false,\"error\":\"");
  pos = append_json_escaped(buf, pos, sizeof(buf), msg ? msg : "error");
  pos += (size_t)snprintf(buf + pos, sizeof(buf) - pos, "\"}");
  send_json_status(fd, status_code, status_text, buf, pos);
}

static void send_file_path_range(
  int fd,
  const char *full_path,
  const char *cache_ctrl,
  const char *range_hdr,
  bool head_only
) {
  struct stat st;
  if (stat(full_path, &st) != 0 || !S_ISREG(st.st_mode)) {
    send_404(fd);
    return;
  }

  int file_fd = open(full_path, O_RDONLY);
  if (file_fd < 0) {
    send_404(fd);
    return;
  }

  long long total = (long long)st.st_size;
  long long start = 0;
  long long end = total > 0 ? total - 1 : 0;
  bool is_partial = false;

  if (range_hdr && total > 0 && ascii_strncasecmp(range_hdr, "bytes=", 6) == 0) {
    const char *spec = range_hdr + 6;
    const char *dash = strchr(spec, '-');
    if (dash) {
      if (dash == spec) {
        long long suffix = strtoll(dash + 1, NULL, 10);
        if (suffix > 0) {
          start = suffix >= total ? 0 : (total - suffix);
          end = total - 1;
          is_partial = true;
        }
      } else {
        char *endptr = NULL;
        long long s = strtoll(spec, &endptr, 10);
        long long e = total - 1;
        if (dash[1] != '\0' && dash[1] != '\r' && dash[1] != '\n' && dash[1] != ',') {
          e = strtoll(dash + 1, NULL, 10);
        }
        if (s >= 0 && s < total) {
          if (e >= total) e = total - 1;
          if (e >= s) {
            start = s;
            end = e;
            is_partial = true;
          }
        }
      }
    }
  }

  long long content_len = total > 0 ? (end - start + 1) : 0;
  char header[640];
  int hlen;
  if (is_partial) {
    hlen = snprintf(
      header, sizeof(header),
      "HTTP/1.1 206 Partial Content\r\n"
      "Content-Type: %s\r\n"
      "Accept-Ranges: bytes\r\n"
      "Content-Range: bytes %lld-%lld/%lld\r\n"
      "Content-Length: %lld\r\n"
      "Access-Control-Allow-Origin: *\r\n"
      "Access-Control-Allow-Methods: GET, POST, HEAD, OPTIONS\r\n"
      "Cache-Control: %s\r\n"
      "Connection: close\r\n\r\n",
      get_mime_type(full_path),
      start, end, total,
      content_len,
      cache_ctrl ? cache_ctrl : "no-cache"
    );
  } else {
    hlen = snprintf(
      header, sizeof(header),
      "HTTP/1.1 200 OK\r\n"
      "Content-Type: %s\r\n"
      "Accept-Ranges: bytes\r\n"
      "Content-Length: %lld\r\n"
      "Access-Control-Allow-Origin: *\r\n"
      "Access-Control-Allow-Methods: GET, POST, HEAD, OPTIONS\r\n"
      "Cache-Control: %s\r\n"
      "Connection: close\r\n\r\n",
      get_mime_type(full_path),
      total,
      cache_ctrl ? cache_ctrl : "no-cache"
    );
  }
  send_all(fd, header, (size_t)hlen);

  if (!head_only && content_len > 0) {
    if (start > 0) {
      lseek(file_fd, (off_t)start, SEEK_SET);
    }
    char buf[16384];
    long long remaining = content_len;
    while (remaining > 0) {
      size_t to_read = remaining < (long long)sizeof(buf) ? (size_t)remaining : sizeof(buf);
      ssize_t r = read(file_fd, buf, to_read);
      if (r <= 0) break;
      send_all(fd, buf, (size_t)r);
      remaining -= (long long)r;
    }
  }

  close(file_fd);
}

static void send_file_path(int fd, const char *full_path, const char *cache_ctrl) {
  send_file_path_range(fd, full_path, cache_ctrl, NULL, false);
}

static int ensure_dir_recursive(const char *path) {
  if (!path || path[0] == '\0') return -1;
  if (dir_exists(path)) return 0;

  char tmp[512];
  snprintf(tmp, sizeof(tmp), "%s", path);
  size_t len = strlen(tmp);
  if (len == 0) return -1;
  if (strcmp(tmp, "/") == 0) return 0;

  for (size_t i = 1; i <= len; i++) {
    if (tmp[i] == '/' || tmp[i] == '\0') {
      char saved = tmp[i];
      tmp[i] = '\0';
      if (dir_exists(tmp)) {
        tmp[i] = saved;
        continue;
      }
      if (mkdir(tmp, 0777) != 0) {
        if (errno != EEXIST || !dir_exists(tmp)) {
          return -1;
        }
      }
      tmp[i] = saved;
    }
  }
  return dir_exists(path) ? 0 : -1;
}

static int compare_font_entries(const void *pa, const void *pb) {
  const font_entry_t *a = (const font_entry_t *)pa;
  const font_entry_t *b = (const font_entry_t *)pb;

  int a_sys = (strcmp(a->source, "system") == 0) ? 1 : 0;
  int b_sys = (strcmp(b->source, "system") == 0) ? 1 : 0;
  if (a_sys != b_sys) return a_sys - b_sys;

  if (!a_sys && a->priority != b->priority) {
    return a->priority - b->priority;
  }

  if (a_sys && b_sys) {
    int a_large = (a->size > 512000LL) ? 1 : 0;
    int b_large = (b->size > 512000LL) ? 1 : 0;
    if (a_large != b_large) return a_large - b_large;
  }

  return ascii_strcasecmp(a->name, b->name);
}

static int compare_dir_file_entries(const void *pa, const void *pb) {
  const dir_file_entry_t *a = (const dir_file_entry_t *)pa;
  const dir_file_entry_t *b = (const dir_file_entry_t *)pb;
  return ascii_strcasecmp(a->name, b->name);
}

static void handle_api_fonts(int client_fd) {
  font_entry_t *entries = (font_entry_t *)calloc(MAX_FONT_ENTRIES, sizeof(font_entry_t));
  char *json = (char *)malloc(JSON_HEAP_BUF_SIZE);
  if (!entries || !json) {
    free(entries);
    free(json);
    send_json(client_fd, "[]", 2);
    return;
  }

  int count = 0;
  for (int si = 0; g_font_sources[si].id != NULL && count < MAX_FONT_ENTRIES; si++) {
    DIR *dir = opendir(g_font_sources[si].dir);
    if (!dir) continue;

    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL && count < MAX_FONT_ENTRIES) {
      if (!is_safe_filename(ent->d_name)) continue;
      if (!has_supported_font_ext(ent->d_name)) continue;
      if (strlen(ent->d_name) >= sizeof(entries[count].name)) continue;

      char full_path[768];
      snprintf(full_path, sizeof(full_path), "%s/%s", g_font_sources[si].dir, ent->d_name);
      struct stat st;
      if (stat(full_path, &st) != 0 || !S_ISREG(st.st_mode)) continue;

      entries[count].source = g_font_sources[si].id;
      entries[count].priority = g_font_sources[si].priority;
      snprintf(entries[count].name, sizeof(entries[count].name), "%s", ent->d_name);
      entries[count].size = (long long)st.st_size;
      count++;
    }
    closedir(dir);
  }

  if (count > 1) {
    qsort(entries, (size_t)count, sizeof(font_entry_t), compare_font_entries);
  }

  size_t pos = 0;
  json[pos++] = '[';
  for (int i = 0; i < count; i++) {
    if (pos + 640 >= JSON_HEAP_BUF_SIZE) break;
    if (i > 0) json[pos++] = ',';
    pos += (size_t)snprintf(json + pos, JSON_HEAP_BUF_SIZE - pos, "{\"source\":\"%s\",\"name\":\"", entries[i].source);
    pos = append_json_escaped(json, pos, JSON_HEAP_BUF_SIZE, entries[i].name);
    pos += (size_t)snprintf(json + pos, JSON_HEAP_BUF_SIZE - pos, "\",\"size\":%lld}", entries[i].size);
  }
  if (pos + 2 <= JSON_HEAP_BUF_SIZE) {
    json[pos++] = ']';
    json[pos] = '\0';
  } else {
    json[JSON_HEAP_BUF_SIZE - 2] = ']';
    json[JSON_HEAP_BUF_SIZE - 1] = '\0';
    pos = JSON_HEAP_BUF_SIZE - 1;
  }

  send_json(client_fd, json, pos);
  free(entries);
  free(json);
}

static void handle_api_font_file(int client_fd, const char *subpath) {
  const char *slash = strchr(subpath, '/');
  if (!slash || slash == subpath) {
    send_404(client_fd);
    return;
  }

  size_t src_len = (size_t)(slash - subpath);
  char source[32];
  if (src_len >= sizeof(source)) {
    send_404(client_fd);
    return;
  }
  memcpy(source, subpath, src_len);
  source[src_len] = '\0';

  const char *base_dir = NULL;
  for (int i = 0; g_font_sources[i].id != NULL; i++) {
    if (strcmp(source, g_font_sources[i].id) == 0) {
      base_dir = g_font_sources[i].dir;
      break;
    }
  }
  if (!base_dir) {
    send_404(client_fd);
    return;
  }

  char decoded_name[256];
  if (!url_decode(slash + 1, decoded_name, sizeof(decoded_name))) {
    send_404(client_fd);
    return;
  }
  if (!is_safe_filename(decoded_name) || !has_supported_font_ext(decoded_name)) {
    send_404(client_fd);
    return;
  }

  char full_path[768];
  snprintf(full_path, sizeof(full_path), "%s/%s", base_dir, decoded_name);
  send_file_path(client_fd, full_path, "public, max-age=3600");
}

static void handle_api_dirs(int client_fd, const char *query) {
  char raw_dir[512] = {0};
  char norm_dir[512] = {0};
  if (!get_query_param(query, "path", raw_dir, sizeof(raw_dir)) || raw_dir[0] == '\0') {
    snprintf(raw_dir, sizeof(raw_dir), "/data");
  }
  if (!is_safe_abs_dir(raw_dir, norm_dir, sizeof(norm_dir))) {
    send_json_error(client_fd, 400, "Bad Request", "invalid directory path");
    return;
  }

  if (!dir_exists(norm_dir)) {
    send_json_error(client_fd, 404, "Not Found", "directory does not exist");
    return;
  }

  DIR *dir = opendir(norm_dir);
  if (!dir) {
    send_json_error(client_fd, 403, "Forbidden", strerror(errno));
    return;
  }

  dir_file_entry_t *subdirs = (dir_file_entry_t *)calloc(MAX_DIR_ENTRIES, sizeof(dir_file_entry_t));
  dir_file_entry_t *files = (dir_file_entry_t *)calloc(MAX_DIR_ENTRIES, sizeof(dir_file_entry_t));
  char *json = (char *)malloc(JSON_HEAP_BUF_SIZE);
  if (!subdirs || !files || !json) {
    closedir(dir);
    free(subdirs);
    free(files);
    free(json);
    send_json_error(client_fd, 500, "Internal Server Error", "out of memory");
    return;
  }

  int dir_count = 0;
  int file_count = 0;
  struct dirent *ent;
  while ((ent = readdir(dir)) != NULL) {
    if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
    if (strlen(ent->d_name) >= 255) continue;

    char full_path[1024];
    if (strcmp(norm_dir, "/") == 0) {
      snprintf(full_path, sizeof(full_path), "/%s", ent->d_name);
    } else {
      snprintf(full_path, sizeof(full_path), "%s/%s", norm_dir, ent->d_name);
    }

    struct stat st;
    if (stat(full_path, &st) != 0) continue;

    if (S_ISDIR(st.st_mode)) {
      if (dir_count < MAX_DIR_ENTRIES) {
        snprintf(subdirs[dir_count].name, sizeof(subdirs[dir_count].name), "%s", ent->d_name);
        subdirs[dir_count].size = 0;
        dir_count++;
      }
    } else if (S_ISREG(st.st_mode) && ends_with_ci(ent->d_name, ".mp4")) {
      if (file_count < MAX_DIR_ENTRIES) {
        snprintf(files[file_count].name, sizeof(files[file_count].name), "%s", ent->d_name);
        files[file_count].size = (long long)st.st_size;
        file_count++;
      }
    }
  }
  closedir(dir);

  if (dir_count > 1) qsort(subdirs, (size_t)dir_count, sizeof(dir_file_entry_t), compare_dir_file_entries);
  if (file_count > 1) qsort(files, (size_t)file_count, sizeof(dir_file_entry_t), compare_dir_file_entries);

  bool writable = (access(norm_dir, W_OK) == 0);
  char parent_dir[512] = {0};
  bool has_parent = false;
  if (strcmp(norm_dir, "/") != 0) {
    has_parent = true;
    const char *last_slash = strrchr(norm_dir, '/');
    if (!last_slash || last_slash == norm_dir) {
      snprintf(parent_dir, sizeof(parent_dir), "/");
    } else {
      size_t plen = (size_t)(last_slash - norm_dir);
      if (plen >= sizeof(parent_dir)) plen = sizeof(parent_dir) - 1;
      memcpy(parent_dir, norm_dir, plen);
      parent_dir[plen] = '\0';
    }
  }

  size_t pos = 0;
  pos += (size_t)snprintf(json + pos, JSON_HEAP_BUF_SIZE - pos, "{\"ok\":true,\"path\":\"");
  pos = append_json_escaped(json, pos, JSON_HEAP_BUF_SIZE, norm_dir);
  if (has_parent) {
    pos += (size_t)snprintf(json + pos, JSON_HEAP_BUF_SIZE - pos, "\",\"parent\":\"");
    pos = append_json_escaped(json, pos, JSON_HEAP_BUF_SIZE, parent_dir);
    pos += (size_t)snprintf(json + pos, JSON_HEAP_BUF_SIZE - pos, "\",");
  } else {
    pos += (size_t)snprintf(json + pos, JSON_HEAP_BUF_SIZE - pos, "\",\"parent\":null,");
  }
  pos += (size_t)snprintf(json + pos, JSON_HEAP_BUF_SIZE - pos, "\"writable\":%s,\"dirs\":[", writable ? "true" : "false");

  for (int i = 0; i < dir_count; i++) {
    if (pos + 512 >= JSON_HEAP_BUF_SIZE) break;
    if (i > 0) json[pos++] = ',';
    json[pos++] = '"';
    pos = append_json_escaped(json, pos, JSON_HEAP_BUF_SIZE, subdirs[i].name);
    json[pos++] = '"';
  }

  pos += (size_t)snprintf(json + pos, JSON_HEAP_BUF_SIZE - pos, "],\"files\":[");
  for (int i = 0; i < file_count; i++) {
    if (pos + 512 >= JSON_HEAP_BUF_SIZE) break;
    if (i > 0) json[pos++] = ',';
    pos += (size_t)snprintf(json + pos, JSON_HEAP_BUF_SIZE - pos, "{\"name\":\"");
    pos = append_json_escaped(json, pos, JSON_HEAP_BUF_SIZE, files[i].name);
    pos += (size_t)snprintf(json + pos, JSON_HEAP_BUF_SIZE - pos, "\",\"size\":%lld}", files[i].size);
  }

  pos += (size_t)snprintf(json + pos, JSON_HEAP_BUF_SIZE - pos, "],\"shortcuts\":[");
  int sc_written = 0;
  for (int i = 0; g_dir_shortcuts[i].path != NULL; i++) {
    if (!dir_exists(g_dir_shortcuts[i].path)) continue;
    if (pos + 512 >= JSON_HEAP_BUF_SIZE) break;
    if (sc_written > 0) json[pos++] = ',';
    bool sc_writable = (access(g_dir_shortcuts[i].path, W_OK) == 0);
    pos += (size_t)snprintf(json + pos, JSON_HEAP_BUF_SIZE - pos, "{\"path\":\"");
    pos = append_json_escaped(json, pos, JSON_HEAP_BUF_SIZE, g_dir_shortcuts[i].path);
    pos += (size_t)snprintf(json + pos, JSON_HEAP_BUF_SIZE - pos, "\",\"label\":\"");
    pos = append_json_escaped(json, pos, JSON_HEAP_BUF_SIZE, g_dir_shortcuts[i].label);
    pos += (size_t)snprintf(json + pos, JSON_HEAP_BUF_SIZE - pos, "\",\"writable\":%s}", sc_writable ? "true" : "false");
    sc_written++;
  }
  pos += (size_t)snprintf(json + pos, JSON_HEAP_BUF_SIZE - pos, "]}");

  send_json(client_fd, json, pos);
  free(subdirs);
  free(files);
  free(json);
}

static void handle_api_mkdir(int client_fd, const char *query) {
  char raw_dir[512] = {0};
  char norm_dir[512] = {0};
  if (!get_query_param(query, "path", raw_dir, sizeof(raw_dir)) ||
      !is_safe_abs_dir(raw_dir, norm_dir, sizeof(norm_dir))) {
    send_json_error(client_fd, 400, "Bad Request", "invalid directory path");
    return;
  }

  if (ensure_dir_recursive(norm_dir) != 0) {
    send_json_error(client_fd, 400, "Bad Request", strerror(errno));
    return;
  }

  char json[768];
  size_t pos = 0;
  pos += (size_t)snprintf(json + pos, sizeof(json) - pos, "{\"ok\":true,\"path\":\"");
  pos = append_json_escaped(json, pos, sizeof(json), norm_dir);
  pos += (size_t)snprintf(json + pos, sizeof(json) - pos, "\"}");
  send_json(client_fd, json, pos);
}

static void handle_api_export_start(int client_fd, const char *query) {
  char w_str[32] = {0}, h_str[32] = {0}, fps_str[32] = {0};
  char raw_dir[512] = {0}, norm_dir[512] = {0}, filename[256] = {0};

  int width = get_query_param(query, "width", w_str, sizeof(w_str)) ? atoi(w_str) : 1920;
  int height = get_query_param(query, "height", h_str, sizeof(h_str)) ? atoi(h_str) : 1080;
  int fps = get_query_param(query, "fps", fps_str, sizeof(fps_str)) ? atoi(fps_str) : 30;

  if (!get_query_param(query, "dir", raw_dir, sizeof(raw_dir)) || raw_dir[0] == '\0') {
    snprintf(raw_dir, sizeof(raw_dir), "/data/homebrew/GRFX00001/exports");
  }
  if (!is_safe_abs_dir(raw_dir, norm_dir, sizeof(norm_dir))) {
    send_json_error(client_fd, 400, "Bad Request", "invalid save directory");
    return;
  }

  if (!get_query_param(query, "filename", filename, sizeof(filename)) || filename[0] == '\0') {
    snprintf(filename, sizeof(filename), "graphix_wallpaper.mp4");
  }

  /* Strip any leading slash/path segments safely */
  const char *slash = strrchr(filename, '/');
  if (slash) {
    memmove(filename, slash + 1, strlen(slash + 1) + 1);
  }
  const char *bslash = strrchr(filename, '\\');
  if (bslash) {
    memmove(filename, bslash + 1, strlen(bslash + 1) + 1);
  }

  if (!is_safe_filename(filename)) {
    send_json_error(client_fd, 400, "Bad Request", "invalid filename");
    return;
  }

  if (!ends_with_ci(filename, ".mp4")) {
    size_t flen = strlen(filename);
    if (flen + 4 >= sizeof(filename)) {
      send_json_error(client_fd, 400, "Bad Request", "filename too long");
      return;
    }
    strcat(filename, ".mp4");
  }

  if (ensure_dir_recursive(norm_dir) != 0) {
    char msg[256];
    snprintf(msg, sizeof(msg), "cannot create folder %s (%s)", norm_dir, strerror(errno));
    log_export_event(true, "START FAIL mkdir %s errno=%d (%s)", norm_dir, errno, strerror(errno));
    send_json_error(client_fd, 400, "Bad Request", msg);
    return;
  }

  char full_path[800];
  if (strcmp(norm_dir, "/") == 0) {
    snprintf(full_path, sizeof(full_path), "/%s", filename);
  } else {
    snprintf(full_path, sizeof(full_path), "%s/%s", norm_dir, filename);
  }

  log_export_event(true, "START %dx%d @ %dfps -> %s", width, height, fps, full_path);

  char err_buf[256] = {0};
  pthread_mutex_lock(&g_export_mutex);
  if (g_export_sess) {
    mp4_enc_cancel(g_export_sess);
    g_export_sess = NULL;
  }
  int rc = mp4_enc_start(&g_export_sess, full_path, width, height, fps, err_buf, sizeof(err_buf));
  pthread_mutex_unlock(&g_export_mutex);

  if (rc != 0) {
    log_export_event(false, "START ERR: %s", err_buf[0] ? err_buf : "mp4_enc_start failed");
    send_json_error(client_fd, 400, "Bad Request", err_buf[0] ? err_buf : "failed to start MP4 export");
    return;
  }

  char json[1024];
  size_t pos = 0;
  pos += (size_t)snprintf(json + pos, sizeof(json) - pos, "{\"ok\":true,\"path\":\"");
  pos = append_json_escaped(json, pos, sizeof(json), full_path);
  pos += (size_t)snprintf(json + pos, sizeof(json) - pos, "\"}");
  send_json(client_fd, json, pos);
}

static void handle_api_export_frame(int client_fd, const char *body, size_t body_len) {
  if (!body || body_len == 0) {
    log_export_event(false, "FRAME ERR: empty frame payload");
    send_json_error(client_fd, 400, "Bad Request", "empty frame payload");
    return;
  }

  char err_buf[256] = {0};
  pthread_mutex_lock(&g_export_mutex);
  int rc = mp4_enc_write_i420(g_export_sess, (const unsigned char *)body, body_len, err_buf, sizeof(err_buf));
  pthread_mutex_unlock(&g_export_mutex);

  if (rc != 0) {
    log_export_event(false, "FRAME ERR (len=%zu): %s", body_len, err_buf[0] ? err_buf : "encode failed");
    send_json_error(client_fd, 400, "Bad Request", err_buf[0] ? err_buf : "frame encode failed");
    return;
  }
  send_json(client_fd, "{\"ok\":true}", 11);
}

static void handle_api_export_finish(int client_fd) {
  long long bytes = 0;
  int frames = 0;
  char saved_path[768] = {0};

  pthread_mutex_lock(&g_export_mutex);
  if (!g_export_sess) {
    pthread_mutex_unlock(&g_export_mutex);
    log_export_event(false, "FINISH ERR: no active export session");
    send_json_error(client_fd, 400, "Bad Request", "no active export session");
    return;
  }
  snprintf(saved_path, sizeof(saved_path), "%s", mp4_enc_get_path(g_export_sess));
  int rc = mp4_enc_finish(g_export_sess, &bytes, &frames);
  g_export_sess = NULL;
  pthread_mutex_unlock(&g_export_mutex);

  if (rc != 0) {
    log_export_event(false, "FINISH ERR: MP4E_close failed for %s", saved_path);
    send_json_error(client_fd, 500, "Internal Server Error", "failed to finalize MP4 file");
    return;
  }

  log_export_event(false, "FINISH OK frames=%d bytes=%lld path=%s", frames, bytes, saved_path);

  char json[1024];
  size_t pos = 0;
  pos += (size_t)snprintf(json + pos, sizeof(json) - pos, "{\"ok\":true,\"path\":\"");
  pos = append_json_escaped(json, pos, sizeof(json), saved_path);
  pos += (size_t)snprintf(json + pos, sizeof(json) - pos, "\",\"bytes\":%lld,\"frames\":%d}", bytes, frames);
  send_json(client_fd, json, pos);
}

static void handle_api_export_cancel(int client_fd) {
  pthread_mutex_lock(&g_export_mutex);
  if (g_export_sess) {
    mp4_enc_cancel(g_export_sess);
    g_export_sess = NULL;
  }
  pthread_mutex_unlock(&g_export_mutex);
  log_export_event(false, "CANCELLED");
  send_json(client_fd, "{\"ok\":true}", 11);
}

static void handle_api_export_selftest(int client_fd, const char *query) {
  char raw_dir[512] = {0};
  char norm_dir[512] = {0};
  if (!get_query_param(query, "dir", raw_dir, sizeof(raw_dir)) || raw_dir[0] == '\0') {
    snprintf(raw_dir, sizeof(raw_dir), "/data/homebrew/GRFX00001/exports");
  }
  if (!is_safe_abs_dir(raw_dir, norm_dir, sizeof(norm_dir))) {
    send_json_error(client_fd, 400, "Bad Request", "invalid selftest dir");
    return;
  }

  if (ensure_dir_recursive(norm_dir) != 0) {
    char msg[256];
    snprintf(msg, sizeof(msg), "ensure_dir_recursive(%s) failed: %s", norm_dir, strerror(errno));
    send_json_error(client_fd, 400, "Bad Request", msg);
    return;
  }
  if (access(norm_dir, W_OK) != 0) {
    char msg[256];
    snprintf(msg, sizeof(msg), "directory not writable (%s): %s", norm_dir, strerror(errno));
    send_json_error(client_fd, 400, "Bad Request", msg);
    return;
  }

  char report[512] = {0};
  int rc = mp4_enc_run_selftest(norm_dir, 1920, 1080, report, sizeof(report));

  char json[1280];
  size_t pos = 0;
  pos += (size_t)snprintf(json + pos, sizeof(json) - pos, "{\"ok\":%s,\"dir\":\"", rc == 0 ? "true" : "false");
  pos = append_json_escaped(json, pos, sizeof(json), norm_dir);
  pos += (size_t)snprintf(json + pos, sizeof(json) - pos, "\",\"detail\":\"");
  pos = append_json_escaped(json, pos, sizeof(json), report);
  pos += (size_t)snprintf(json + pos, sizeof(json) - pos, "\"}");
  send_json_status(client_fd, rc == 0 ? 200 : 500, rc == 0 ? "OK" : "Internal Server Error", json, pos);
}

static size_t parse_content_length(const char *headers, size_t hdr_len) {
  const char *end = headers + hdr_len;
  const char *line = headers;
  while (line < end) {
    const char *eol = (const char *)memchr(line, '\n', (size_t)(end - line));
    size_t line_len = eol ? (size_t)(eol - line) : (size_t)(end - line);
    if (line_len >= 15 && ascii_strncasecmp(line, "Content-Length:", 15) == 0) {
      const char *val = line + 15;
      while (val < line + line_len && (*val == ' ' || *val == '\t')) val++;
      long long parsed = strtoll(val, NULL, 10);
      if (parsed < 0) return 0;
      return (size_t)parsed;
    }
    if (!eol) break;
    line = eol + 1;
  }
  return 0;
}

static bool has_expect_100_continue(const char *headers, size_t hdr_len) {
  const char *end = headers + hdr_len;
  const char *line = headers;
  while (line < end) {
    const char *eol = (const char *)memchr(line, '\n', (size_t)(end - line));
    size_t line_len = eol ? (size_t)(eol - line) : (size_t)(end - line);
    if (line_len >= 7 && ascii_strncasecmp(line, "Expect:", 7) == 0) {
      for (size_t i = 7; i + 12 <= line_len; i++) {
        if (ascii_strncasecmp(line + i, "100-continue", 12) == 0) {
          return true;
        }
      }
    }
    if (!eol) break;
    line = eol + 1;
  }
  return false;
}

static void parse_range_header(const char *headers, size_t hdr_len, char *out, size_t out_cap) {
  if (!out || out_cap == 0) return;
  out[0] = '\0';
  const char *end = headers + hdr_len;
  const char *line = headers;
  while (line < end) {
    const char *eol = (const char *)memchr(line, '\n', (size_t)(end - line));
    size_t line_len = eol ? (size_t)(eol - line) : (size_t)(end - line);
    if (line_len >= 6 && ascii_strncasecmp(line, "Range:", 6) == 0) {
      const char *val = line + 6;
      const char *line_end = line + line_len;
      while (val < line_end && (*val == ' ' || *val == '\t')) val++;
      while (line_end > val && (line_end[-1] == '\r' || line_end[-1] == '\n' || line_end[-1] == ' ')) line_end--;
      size_t vlen = (size_t)(line_end - val);
      if (vlen >= out_cap) vlen = out_cap - 1;
      memcpy(out, val, vlen);
      out[vlen] = '\0';
      return;
    }
    if (!eol) break;
    line = eol + 1;
  }
}

static void handle_client(int client_fd) {
  char hdr_buf[4096];
  size_t hdr_len = 0;
  char *hdr_end = NULL;

  while (hdr_len + 1 < sizeof(hdr_buf)) {
    ssize_t n = recv(client_fd, hdr_buf + hdr_len, sizeof(hdr_buf) - 1 - hdr_len, 0);
    if (n <= 0) {
      if (n < 0 && errno == EINTR) continue;
      close(client_fd);
      return;
    }
    hdr_len += (size_t)n;
    hdr_buf[hdr_len] = '\0';
    hdr_end = strstr(hdr_buf, "\r\n\r\n");
    if (hdr_end) break;
  }

  if (!hdr_end) {
    close(client_fd);
    return;
  }

  size_t hdr_bytes = (size_t)(hdr_end - hdr_buf) + 4;
  size_t leftover_len = hdr_len - hdr_bytes;

  char method[16] = {0};
  char raw_target[1024] = {0};
  if (sscanf(hdr_buf, "%15s %1023s", method, raw_target) != 2) {
    close(client_fd);
    return;
  }

  if (strcmp(method, "OPTIONS") == 0) {
    send_204_options(client_fd);
    close(client_fd);
    return;
  }

  char raw_path[512] = {0};
  const char *query = "";
  char *q = strchr(raw_target, '?');
  if (q) {
    size_t plen = (size_t)(q - raw_target);
    if (plen >= sizeof(raw_path)) plen = sizeof(raw_path) - 1;
    memcpy(raw_path, raw_target, plen);
    raw_path[plen] = '\0';
    query = q + 1;
  } else {
    snprintf(raw_path, sizeof(raw_path), "%s", raw_target);
  }

  size_t content_length = parse_content_length(hdr_buf, hdr_bytes);
  if (content_length > MAX_POST_BODY_SIZE) {
    send_json_error(client_fd, 400, "Bad Request", "payload too large");
    close(client_fd);
    return;
  }

  if (content_length > 0 && has_expect_100_continue(hdr_buf, hdr_bytes)) {
    send_all(client_fd, "HTTP/1.1 100 Continue\r\n\r\n", 25);
  }

  char *body = NULL;
  if (content_length > 0) {
    body = (char *)malloc(content_length + 1);
    if (!body) {
      send_json_error(client_fd, 500, "Internal Server Error", "out of memory");
      close(client_fd);
      return;
    }
    size_t copied = leftover_len < content_length ? leftover_len : content_length;
    if (copied > 0) {
      memcpy(body, hdr_buf + hdr_bytes, copied);
    }
    while (copied < content_length) {
      ssize_t n = recv(client_fd, body + copied, content_length - copied, 0);
      if (n <= 0) {
        if (n < 0 && errno == EINTR) continue;
        free(body);
        close(client_fd);
        return;
      }
      copied += (size_t)n;
    }
    body[content_length] = '\0';
  }

  if (strstr(raw_path, "..") != NULL) {
    send_404(client_fd);
  } else if (strcmp(raw_path, "/api/shutdown") == 0) {
    const char *ok_resp =
      "HTTP/1.1 200 OK\r\n"
      "Content-Type: text/plain\r\n"
      "Access-Control-Allow-Origin: *\r\n"
      "Content-Length: 2\r\n"
      "Connection: close\r\n\r\n"
      "OK";
    send_all(client_fd, ok_resp, strlen(ok_resp));
    g_running = 0;
    if (g_listen_fd >= 0) {
      shutdown(g_listen_fd, SHUT_RDWR);
      close(g_listen_fd);
      g_listen_fd = -1;
    }
  } else if (strcmp(raw_path, "/api/capabilities") == 0) {
    const char *caps = "{\"version\":3,\"fonts\":true,\"dirs\":true,\"mp4Export\":true}";
    send_json(client_fd, caps, strlen(caps));
  } else if (strcmp(raw_path, "/api/fonts") == 0) {
    handle_api_fonts(client_fd);
  } else if (strncmp(raw_path, "/api/font/", 10) == 0) {
    handle_api_font_file(client_fd, raw_path + 10);
  } else if (strcmp(raw_path, "/api/dirs") == 0) {
    handle_api_dirs(client_fd, query);
  } else if (strcmp(raw_path, "/api/mkdir") == 0 && strcmp(method, "POST") == 0) {
    handle_api_mkdir(client_fd, query);
  } else if (strcmp(raw_path, "/api/export/start") == 0 && strcmp(method, "POST") == 0) {
    handle_api_export_start(client_fd, query);
  } else if (strcmp(raw_path, "/api/export/frame") == 0 && strcmp(method, "POST") == 0) {
    handle_api_export_frame(client_fd, body, content_length);
  } else if (strcmp(raw_path, "/api/export/finish") == 0 && strcmp(method, "POST") == 0) {
    handle_api_export_finish(client_fd);
  } else if (strcmp(raw_path, "/api/export/cancel") == 0 && strcmp(method, "POST") == 0) {
    handle_api_export_cancel(client_fd);
  } else if (strcmp(raw_path, "/api/export/selftest") == 0) {
    handle_api_export_selftest(client_fd, query);
  } else {
    const char *rel = (strcmp(raw_path, "/") == 0) ? "/index.html" : raw_path;
    char full_path[1024];
    snprintf(full_path, sizeof(full_path), "%s%s", g_web_root, rel);
    char range_hdr[128];
    parse_range_header(hdr_buf, hdr_bytes, range_hdr, sizeof(range_hdr));
    send_file_path_range(
      client_fd,
      full_path,
      "no-cache",
      range_hdr[0] ? range_hdr : NULL,
      strcmp(method, "HEAD") == 0
    );
  }

  free(body);
  close(client_fd);
}

static void *client_worker(void *arg) {
  int client_fd = *(int *)arg;
  free(arg);

  struct timeval rcv_tv;
  rcv_tv.tv_sec = 15;
  rcv_tv.tv_usec = 0;
  setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &rcv_tv, sizeof(rcv_tv));

  struct timeval snd_tv;
  snd_tv.tv_sec = 10;
  snd_tv.tv_usec = 0;
  setsockopt(client_fd, SOL_SOCKET, SO_SNDTIMEO, &snd_tv, sizeof(snd_tv));

  handle_client(client_fd);
  return NULL;
}

static void try_shutdown_port(uint16_t port) {
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return;

  struct timeval tv;
  tv.tv_sec = 0;
  tv.tv_usec = 300000;
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

  if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0) {
    const char *req = "GET /api/shutdown HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n";
    send_all(fd, req, strlen(req));
    char dump[128];
    (void)recv(fd, dump, sizeof(dump), 0);
  }
  close(fd);
}

static int bind_loopback_port(uint16_t port, int *out_errno) {
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
    if (out_errno) *out_errno = errno;
    return -1;
  }

  int opt = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

  if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
    if (out_errno) *out_errno = errno;
    close(fd);
    return -1;
  }
  return fd;
}

static int bind_with_shutdown_retry(uint16_t port) {
  int err = 0;
  int fd = bind_loopback_port(port, &err);
  if (fd >= 0) return fd;
  if (err != EADDRINUSE) return -1;

  try_shutdown_port(port);
  for (int i = 0; i < 8; i++) {
    usleep(50000);
    err = 0;
    fd = bind_loopback_port(port, &err);
    if (fd >= 0) return fd;
    if (err != EADDRINUSE) break;
  }
  return -1;
}

static void run_startup_selftest(uint16_t bound_port) {
  int liveshell_rc = ensure_dir_recursive("/data/LiveShell/video");
  int liveshell_err = errno;
  int exports_rc = ensure_dir_recursive("/data/homebrew/GRFX00001/exports");
  int exports_err = errno;

  char report[512] = {0};
  int enc_rc = -1;
  if (exports_rc == 0) {
    enc_rc = mp4_enc_run_selftest("/data/homebrew/GRFX00001/exports", 1920, 1080, report, sizeof(report));
  } else {
    snprintf(report, sizeof(report), "SKIPPED exports_dir_err=%s", strerror(exports_err));
  }

  FILE *fp = fopen("/data/homebrew/GRFX00001/selftest.log", "wb");
  if (fp) {
    fprintf(fp, "PORT=%u\n", (unsigned)bound_port);
    fprintf(fp, "WEB_ROOT=%s\n", g_web_root);
    fprintf(fp, "LIVESHELL_DIR=%s (errno=%d %s)\n", liveshell_rc == 0 ? "OK" : "FAIL", liveshell_err, strerror(liveshell_err));
    fprintf(fp, "EXPORTS_DIR=%s (errno=%d %s)\n", exports_rc == 0 ? "OK" : "FAIL", exports_err, strerror(exports_err));
    fprintf(fp, "SELFTEST_1080P=%s %s\n", enc_rc == 0 ? "OK" : "FAIL", report);
    fclose(fp);
  }
}

int main(void) {
  signal(SIGINT, handle_signal);
  signal(SIGTERM, handle_signal);
  signal(SIGPIPE, SIG_IGN);

  detect_web_root();

  uint16_t bound_port = GRAPHIX_PORT;
  g_listen_fd = bind_with_shutdown_retry(GRAPHIX_PORT);
  if (g_listen_fd < 0) {
    bound_port = GRAPHIX_FALLBACK_PORT;
    g_listen_fd = bind_with_shutdown_retry(GRAPHIX_FALLBACK_PORT);
    if (g_listen_fd < 0) {
      perror("bind");
      return EXIT_FAILURE;
    }
    printf("graphix daemon listening on fallback 127.0.0.1:%d\n", GRAPHIX_FALLBACK_PORT);
  } else {
    printf("graphix daemon listening on 127.0.0.1:%d\n", GRAPHIX_PORT);
  }

  if (listen(g_listen_fd, 32) < 0) {
    perror("listen");
    close(g_listen_fd);
    return EXIT_FAILURE;
  }

  run_startup_selftest(bound_port);

  pthread_attr_t attr;
  bool attr_ok = (pthread_attr_init(&attr) == 0);
  if (attr_ok) {
    pthread_attr_setstacksize(&attr, 2 * 1024 * 1024);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  }

  while (g_running) {
    int fd = g_listen_fd;
    if (fd < 0) break;
    int client_fd = accept(fd, NULL, NULL);
    if (client_fd < 0) {
      if (errno == EINTR) continue;
      if (!g_running || g_listen_fd < 0) break;
      usleep(10000);
      continue;
    }
    int *fd_ptr = (int *)malloc(sizeof(int));
    if (!fd_ptr) {
      close(client_fd);
      continue;
    }
    *fd_ptr = client_fd;
    pthread_t ctid;
    if (pthread_create(&ctid, attr_ok ? &attr : NULL, client_worker, fd_ptr) == 0) {
      if (!attr_ok) pthread_detach(ctid);
    } else {
      free(fd_ptr);
      handle_client(client_fd);
    }
  }

  if (attr_ok) pthread_attr_destroy(&attr);

  if (g_listen_fd >= 0) {
    close(g_listen_fd);
    g_listen_fd = -1;
  }
  return EXIT_SUCCESS;
}
