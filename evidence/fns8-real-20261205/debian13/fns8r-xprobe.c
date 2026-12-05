#include <sys/select.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <stdio.h>

int main(void) {
    Display *d = XOpenDisplay(NULL);
    if (d == NULL) {
        printf("NO_DISPLAY\n");
        return 1;
    }
    Window root = RootWindow(d, DefaultScreen(d));
    KeyCode kc = XKeysymToKeycode(d, XStringToKeysym("F12"));
    printf("KEYCODE=%d\n", (int)kc);
    fflush(stdout);
    XSelectInput(d, root, KeyPressMask | KeyReleaseMask);
    XGrabKey(d, (int)kc, ControlMask | Mod1Mask, root, True, GrabModeAsync, GrabModeAsync);
    XSync(d, False);
    printf("GRABBED\n");
    fflush(stdout);
    for (int i = 0; i < 400; ++i) {
        if (XPending(d) == 0) {
            struct timeval tv;
            tv.tv_sec = 0;
            tv.tv_usec = 50000;
            select(0, NULL, NULL, NULL, &tv);
            continue;
        }
        XEvent e;
        XNextEvent(d, &e);
        if (e.type == KeyPress) {
            printf("KEYPRESS state=0x%x keycode=%d window=0x%lx\n", (unsigned)e.xkey.state,
                   (int)e.xkey.keycode, e.xkey.window);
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
