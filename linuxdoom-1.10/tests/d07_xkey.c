/*
 * d07_xkey.c - D07 TEST TOOL: presses keys in the graphical client's window.
 *
 *   d07_xkey DISPLAY KEY [KEY...]
 *
 * KEY is escape, up, down, enter, or one letter or digit. Each key is a
 * KeyPress and a KeyRelease sent with XSendEvent to every mapped child of
 * the root window, 300 ms apart, so the client's own event loop reads
 * them the way it reads a keyboard. Meant for an X server with one
 * window and no window manager (Xephyr in the smoke tests).
 *
 * Exit code: 0 keys sent, 1 usage, 2 no display, 3 no window.
 */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>

static KeySym key_of(const char *name)
{
    if (!strcmp(name, "escape")) return XK_Escape;
    if (!strcmp(name, "up")) return XK_Up;
    if (!strcmp(name, "down")) return XK_Down;
    if (!strcmp(name, "enter")) return XK_Return;
    if (strlen(name) == 1) return (KeySym)(unsigned char)name[0];
    return NoSymbol;
}

/* The window goes away as soon as the client acts on the last key. */
static int ignore_error(Display *d, XErrorEvent *e)
{
    (void)d; (void)e;
    return 0;
}

static void send_key(Display *d, Window w, KeyCode code, int press)
{
    XEvent ev;

    memset(&ev, 0, sizeof ev);
    ev.xkey.type = press ? KeyPress : KeyRelease;
    ev.xkey.display = d;
    ev.xkey.window = w;
    ev.xkey.root = DefaultRootWindow(d);
    ev.xkey.subwindow = None;
    ev.xkey.time = CurrentTime;
    ev.xkey.x = ev.xkey.y = ev.xkey.x_root = ev.xkey.y_root = 1;
    ev.xkey.same_screen = True;
    ev.xkey.keycode = code;
    XSendEvent(d, w, True, press ? KeyPressMask : KeyReleaseMask, &ev);
}

int main(int argc, char **argv)
{
    Display *d;
    Window root, parent, *kids = NULL;
    unsigned int nkids = 0, i;
    int k, sent = 0;

    if (argc < 3) {
        fprintf(stderr, "usage: d07_xkey DISPLAY KEY [KEY...]\n");
        return 1;
    }
    for (k = 2; k < argc; k++)
        if (key_of(argv[k]) == NoSymbol) {
            fprintf(stderr, "d07_xkey: unknown key %s\n", argv[k]);
            return 1;
        }
    d = XOpenDisplay(argv[1]);
    if (!d) {
        fprintf(stderr, "d07_xkey: cannot open display %s\n", argv[1]);
        return 2;
    }
    XSetErrorHandler(ignore_error);
    if (!XQueryTree(d, DefaultRootWindow(d), &root, &parent, &kids, &nkids))
        nkids = 0;
    for (k = 2; k < argc; k++) {
        KeyCode code = XKeysymToKeycode(d, key_of(argv[k]));
        int press;

        for (press = 1; press >= 0; press--) {
            if (press)
                sent = 0;
            for (i = 0; i < nkids; i++) {
                XWindowAttributes a;

                if (!XGetWindowAttributes(d, kids[i], &a) || a.map_state != IsViewable)
                    continue;
                send_key(d, kids[i], code, press);
                sent++;
            }
            XFlush(d);
            usleep(press ? 80000 : 300000);
        }
    }
    if (kids)
        XFree(kids);
    XCloseDisplay(d);
    if (!sent) {
        fprintf(stderr, "d07_xkey: no mapped window on %s\n", argv[1]);
        return 3;
    }
    printf("d07_xkey: %d keys sent\n", argc - 2);
    return 0;
}
