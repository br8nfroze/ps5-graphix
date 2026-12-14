/*
 * graphix — Native PS5 / PS4 Home Screen eboot.bin (OpenOrbis Toolchain)
 * Title ID: GRFX00001
 *
 * Mounts /app0/app0 (and /data/homebrew/GRFX00001/app0 fallback), serves the
 * 100% offline Three.js + DualSense studio over loopback 127.0.0.1:3738+,
 * and launches the PlayStation WebView.
 */

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#define GRAPHIX_PORT_BASE 3738
#define GRAPHIX_PORT_MAX  3748

/* PlayStation System / User Service symbols (linked via OpenOrbis stubs) */
int32_t sceUserServiceInitialize(void *initParams);
int32_t sceUserServiceTerminate(void);
int32_t sceSystemServiceHideSplashScreen(void);
int32_t sceSystemServiceLaunchWebBrowser(const char *uri, void *param);

static volatile sig_atomic_t g_running = 1;
static int g_listen_fd = -1;
static volatile int g_bound_port = 0;
static char g_web_root[512] = "/app0/app0";

static bool file_exists(const char *path) {
  struct stat st;
  return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static void detect_web_root(void) {
  const char *candidates[] = {
    "/app0/app0",
    "/app0",
    "/data/homebrew/GRFX00001/app0",
    "/data/homebrew/graphix/app0",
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

static const char *get_mime_type(const char *path) {
  const char *ext = strrchr(path, '.');
  if (!ext) return "application/octet-stream";
  if (strcmp(ext, ".html") == 0 || strcmp(ext, ".htm") == 0) return "text/html; charset=utf-8";
  if (strcmp(ext, ".js") == 0)   return "application/javascript; charset=utf-8";
  if (strcmp(ext, ".css") == 0)  return "text/css; charset=utf-8";
  if (strcmp(ext, ".json") == 0) return "application/json; charset=utf-8";
  if (strcmp(ext, ".png") == 0)  return "image/png";
  if (strcmp(ext, ".jpg") == 0 || strcmp(ext, ".jpeg") == 0) return "image/jpeg";
  if (strcmp(ext, ".woff2") == 0) return "font/woff2";
  if (strcmp(ext, ".woff") == 0)  return "font/woff";
  if (strcmp(ext, ".ttf") == 0)   return "font/ttf";
  if (strcmp(ext, ".otf") == 0)   return "font/otf";
  if (strcmp(ext, ".svg") == 0)   return "image/svg+xml";
  return "application/octet-stream";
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
    "Content-Length: 9\r\n"
    "Connection: close\r\n\r\n"
    "Not Found";
  send_all(fd, resp, strlen(resp));
}

static void handle_client(int client_fd) {
  char req[2048];
  ssize_t n = recv(client_fd, req, sizeof(req) - 1, 0);
  if (n <= 0) {
    close(client_fd);
    return;
  }
  req[n] = '\0';

  char method[16] = {0};
  char raw_path[512] = {0};
  if (sscanf(req, "%15s %511s", method, raw_path) != 2) {
    close(client_fd);
    return;
  }

  char *q = strchr(raw_path, '?');
  if (q) *q = '\0';

  if (strstr(raw_path, "..") != NULL) {
    send_404(client_fd);
    close(client_fd);
    return;
  }

  const char *rel = (strcmp(raw_path, "/") == 0) ? "/index.html" : raw_path;
  char full_path[1024];
  snprintf(full_path, sizeof(full_path), "%s%s", g_web_root, rel);

  struct stat st;
  if (stat(full_path, &st) != 0 || !S_ISREG(st.st_mode)) {
    send_404(client_fd);
    close(client_fd);
    return;
  }

  int fd = open(full_path, O_RDONLY);
  if (fd < 0) {
    send_404(client_fd);
    close(client_fd);
    return;
  }

  char header[512];
  int hlen = snprintf(
    header, sizeof(header),
    "HTTP/1.1 200 OK\r\n"
    "Content-Type: %s\r\n"
    "Content-Length: %lld\r\n"
    "Cache-Control: no-cache\r\n"
    "Connection: close\r\n\r\n",
    get_mime_type(full_path),
    (long long)st.st_size
  );
  send_all(client_fd, header, (size_t)hlen);

  char buf[16384];
  ssize_t r;
  while ((r = read(fd, buf, sizeof(buf))) > 0) {
    send_all(client_fd, buf, (size_t)r);
  }

  close(fd);
  close(client_fd);
}

static void *client_worker(void *arg) {
  int client_fd = *(int *)arg;
  free(arg);

  struct timeval tv;
  tv.tv_sec = 2;
  tv.tv_usec = 0;
  setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  setsockopt(client_fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

  handle_client(client_fd);
  return NULL;
}

static void *http_server_thread(void *arg) {
  (void)arg;

  g_listen_fd = socket(AF_INET, SOCK_STREAM, 0);
  if (g_listen_fd < 0) {
    return NULL;
  }

  int opt = 1;
  setsockopt(g_listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

  int bound_port = 0;
  for (int port = GRAPHIX_PORT_BASE; port <= GRAPHIX_PORT_MAX; port++) {
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(g_listen_fd, (struct sockaddr *)&addr, sizeof(addr)) == 0) {
      bound_port = port;
      break;
    }
  }

  if (bound_port == 0) {
    close(g_listen_fd);
    g_listen_fd = -1;
    return NULL;
  }

  if (listen(g_listen_fd, 32) < 0) {
    close(g_listen_fd);
    g_listen_fd = -1;
    return NULL;
  }

  g_bound_port = bound_port;

  while (g_running) {
    int client_fd = accept(g_listen_fd, NULL, NULL);
    if (client_fd < 0) {
      if (errno == EINTR) continue;
      if (!g_running) break;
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
    if (pthread_create(&ctid, NULL, client_worker, fd_ptr) == 0) {
      pthread_detach(ctid);
    } else {
      free(fd_ptr);
      handle_client(client_fd);
    }
  }

  if (g_listen_fd >= 0) {
    close(g_listen_fd);
    g_listen_fd = -1;
  }
  return NULL;
}

int main(void) {
  sceSystemServiceHideSplashScreen();
  sceUserServiceInitialize(NULL);

  detect_web_root();

  pthread_t srv_tid;
  if (pthread_create(&srv_tid, NULL, http_server_thread, NULL) == 0) {
    pthread_detach(srv_tid);
  }

  for (int i = 0; i < 40 && g_bound_port == 0; i++) {
    usleep(25000);
  }

  char url[128];
  snprintf(url, sizeof(url), "http://127.0.0.1:%d/index.html",
           g_bound_port ? g_bound_port : GRAPHIX_PORT_BASE);

  sceSystemServiceLaunchWebBrowser(url, NULL);

  while (g_running) {
    sleep(1);
  }

  sceUserServiceTerminate();
  return 0;
}
