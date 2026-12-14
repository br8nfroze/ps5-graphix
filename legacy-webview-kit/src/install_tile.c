#include <stdio.h>

int sceAppInstUtilInitialize(void);
int sceAppInstUtilAppInstallTitleDir(const char *, const char *, void *);

int main(void) {
  int err = sceAppInstUtilInitialize();
  if (err) {
    printf("sceAppInstUtilInitialize: %x\n", err);
    return -1;
  }
  err = sceAppInstUtilAppInstallTitleDir("GRFX00001", "/user/app/", 0);
  if (err) {
    printf("sceAppInstUtilAppInstallTitleDir: %x\n", err);
    return -1;
  }
  return 0;
}
