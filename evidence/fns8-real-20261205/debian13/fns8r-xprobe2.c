#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XTest.h>
#include <X11/keysym.h>
#include <stdio.h>
#include <unistd.h>

int main(void) {
    Display *d = XOpenDisplay(NULL);
    if (d == NULL) {
        printf("NO_DISPLAY\n");
        return 1;
    }
    Window root = RootWindow(d, DefaultScreen(d));
    KeyCode kc_ctrl = XKeysymToKeycode(d, XK_Control_L);
    KeyCode kc_alt = XKeysymToKeycode(d, XK_Alt_L);
    KeyCode kc_f12 = XKeysymToKeycode(d, XK_F12);
    printf("KEYCODES ctrl=%d alt=%d f12=%d\n", (int)kc_ctrl, (int)kc_alt, (int)kc_f12);
    XSelectInput(d, root, KeyPressMask | KeyReleaseMask);
    XGrabKey(d, (int)kc_f12, ControlMask | Mod1Mask, root, True, GrabModeAsync, GrabModeAsync);
    XSync(d, False);
    printf("GRABBED\n");
    fflush(stdout);

    XTestFakeKeyEvent(d, kc_ctrl, True, 0);
    XTestFakeKeyEvent(d, kc_alt, True, 0);
    XTestFakeKeyEvent(d, kc_f12, True, 0);
    XSync(d, False);
    usleep(150000);
    XTestFakeKeyEvent(d, kc_f12, False, 0);
    XTestFakeKeyEvent(d, kc_alt, False, 0);
    XTestFakeKeyEvent(d, kc_ctrl, False, 0);
    XSync(d, False);

    for (int i = 0; i < 40; ++i) {
        if (XPending(d) == 0) {
            usleep(20000);
            continue;
        }
        XEvent e;
        XNextEvent(d, &e);
        if (e.type == KeyPress) {
            printf("KEYPRESS state=0x%x keycode=%d\n", (unsigned)e.xkey.state, (int)e.xkey.keycode);
        } else if (e.type == KeyRelease) {
            printf("KEYRELEASE keycode=%d\n", (int)e.xkey.keycode);
        } else {
            printf("OTHER type=%d\n", (int)e.type);
        }
        fflush(stdout);
    }
    printf("PROBE_END\n");
    return 0;
}
