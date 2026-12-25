/* Skyrim touch controls for iOS (Added, iOS): the bridge. See SkyrimTouchBridge.h. */
#include "SkyrimTouchBridge.h"
#include "../../engine/input/xinput_shm64.h"
#include <fcntl.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static SeXInputShm64 *shared;
static int shared_fd = -1;

int SkyrimTouchBridge_Open(const char *path)
{
    if (shared)
        return 1;
    if (!path || !*path)
        return 0;
    int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0)
        return 0;
    if (ftruncate(fd, (off_t)sizeof(SeXInputShm64))) {
        close(fd);
        return 0;
    }
    void *m = mmap(NULL, sizeof(SeXInputShm64), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (m == MAP_FAILED) {
        close(fd);
        return 0;
    }
    shared = (SeXInputShm64 *)m;
    shared_fd = fd;
    memset(shared, 0, sizeof *shared);      /* magic set by the first publish */
    SkyrimPad idle;
    memset(&idle, 0, sizeof idle);
    SkyrimTouchBridge_Publish(&idle, 0, 0);
    return 1;
}

int SkyrimTouchBridge_Ready(void) { return shared != NULL; }

void SkyrimTouchBridge_Publish(const SkyrimPad *pad, int cursor_x, int cursor_y)
{
    if (!shared || !pad)
        return;
    SeXInputSnapshot64 s;
    memset(&s, 0, sizeof s);
    s.buttons = pad->buttons;
    s.left_trigger = pad->lt;
    s.right_trigger = pad->rt;
    s.thumb_lx = pad->lx; s.thumb_ly = pad->ly;
    s.thumb_rx = pad->rx; s.thumb_ry = pad->ry;
    s.cursor_x = cursor_x; s.cursor_y = cursor_y;
    s.mouse_buttons = 0;
    se_xinput_shm_publish(shared, &s);
}

void SkyrimTouchBridge_Close(void)
{
    if (shared)
        munmap(shared, sizeof(SeXInputShm64));
    if (shared_fd >= 0)
        close(shared_fd);
    shared = NULL;
    shared_fd = -1;
}
