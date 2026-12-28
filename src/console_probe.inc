/* CONSOLE_V1: a handheld where SDL finds no screen. Says in the log which step fails: SDL's
 * KMSDRM driver needs these two libraries (loaded with dlopen, their error is never shown), a
 * card with a connected screen, and to be the only owner of it (the DRM master). */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
static void console_probe(void) {
    static const char *GBM[] = { "gbm_device_is_format_supported", "gbm_device_destroy", "gbm_create_device", "gbm_bo_get_width",
        "gbm_bo_get_height", "gbm_bo_get_stride", "gbm_bo_get_format", "gbm_bo_get_handle", "gbm_bo_write", "gbm_bo_get_device",
        "gbm_bo_set_user_data", "gbm_bo_get_user_data", "gbm_bo_destroy", "gbm_bo_create", "gbm_surface_create",
        "gbm_surface_destroy", "gbm_surface_lock_front_buffer", "gbm_surface_release_buffer", "gbm_bo_get_fd" };
    void *g = dlopen("libmali-utgard-400-r7p0-gbm.so", RTLD_NOW);
    od2_log("probe: libmali %s", g ? "ok" : dlerror());
    for (size_t i = 0; g && i < sizeof GBM / sizeof *GBM; i++) if (!dlsym(g, GBM[i])) od2_log("probe: libmali has no %s", GBM[i]);
    void *d = dlopen("libdrm.so.2", RTLD_NOW);
    od2_log("probe: libdrm %s", d ? "ok" : dlerror());
    struct res { int nfb; void *fb; int ncrtc; void *crtc; int nconn; unsigned *conn; int nenc; void *enc; } *r;
    struct conn { unsigned id, enc, type, type_id; int connection; unsigned mmw, mmh; int subpixel, nmodes; } *c;
    struct res *(*get_res)(int) = d ? (struct res *(*)(int))dlsym(d, "drmModeGetResources") : NULL;
    struct conn *(*get_conn)(int, unsigned) = d ? (struct conn *(*)(int, unsigned))dlsym(d, "drmModeGetConnector") : NULL;
    for (int n = 0; n < 4; n++) {
        char p[40]; snprintf(p, sizeof p, "/dev/dri/card%d", n);
        int fd = open(p, O_RDWR | O_CLOEXEC);
        if (fd < 0) { if (n == 0 || errno != ENOENT) od2_log("probe: %s: %s", p, strerror(errno)); continue; }
        int m = ioctl(fd, _IO('d', 0x1e));                                      /* SET_MASTER */
        od2_log("probe: %s open, master: %s", p, m ? strerror(errno) : "ok");
        unsigned magic = 0; m = ioctl(fd, _IOW('d', 0x11, unsigned), &magic);   /* what SDL asks: EACCES = not the owner */
        od2_log("probe: auth magic: %s", m ? strerror(errno) : "ok");
        r = get_res ? get_res(fd) : NULL;
        if (!r) od2_log("probe: no resources: %s", strerror(errno));
        else {
            od2_log("probe: %d crtc, %d connectors, %d encoders", r->ncrtc, r->nconn, r->nenc);
            for (int i = 0; get_conn && i < r->nconn; i++) if ((c = get_conn(fd, r->conn[i])))
                od2_log("probe: connector %u type %u: %s, %d modes", c->id, c->type, c->connection == 1 ? "connected" : "not connected", c->nmodes);
        }
        close(fd);
    }
}
