#include <time.h>
// The Mac window: shows the Metal layer and turns Cocoa events into Windows messages.
#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>
#include "window.h"
#include "../cloud/cloud.h"
#include "game.h"
static NSWindow *window; static CAMetalLayer *layer; static int gw = 1280, gh = 720;
@interface GameView : NSView @end
@implementation GameView
- (BOOL)acceptsFirstResponder { return YES; } - (BOOL)wantsUpdateLayer { return YES; } - (CALayer *)makeBackingLayer { return layer; }
- (void)keyDown:(NSEvent *)e {} // handled in win_pump; stops the system beep
@end
// DOW_SCREEN=full covers the screen, DOW_SCREEN=window opens a window that fits it, DOW_SCREEN=1664x768 sets a size (tests); without it the game's own settings choose the size.
@interface FullWindow : NSWindow @end
@implementation FullWindow - (BOOL)canBecomeKeyWindow { return YES; } - (BOOL)canBecomeMainWindow { return YES; } @end
static int full(void) { const char *s = getenv("DOW_SCREEN"); return s && !strcmp(s, "full"); }
static NSRect screen_area(void) { NSScreen *s = NSScreen.mainScreen; NSRect r = full() ? s.frame : s.visibleFrame; if (full()) r.size.height -= s.safeAreaInsets.top; return r; } // below a camera housing
__attribute__((constructor)) static void choose_mode(void) {
  if (!getenv("DOW_SCREEN") || getenv("DOW_ARGS")) return;
  @autoreleasepool {
    NSScreen *s = NSScreen.mainScreen; NSRect r = screen_area(); if (!s || r.size.height < 100) return; int w, h;
    if (sscanf(getenv("DOW_SCREEN"), "%dx%d", &w, &h) == 2) {} else if (full()) { h = MIN(r.size.height * s.backingScaleFactor, 1080); w = h * r.size.width / r.size.height; win_screen[0] = r.size.width * s.backingScaleFactor; win_screen[1] = r.size.height * s.backingScaleFactor; } else { h = MAX(600, MIN(r.size.height * .85, r.size.width * .85 * 9 / 16)); w = h * 16 / 9; }
    win_extra_mode[0] = MAX(w & ~7, 800); win_extra_mode[1] = h & ~1; char a[64]; snprintf(a, sizeof a, "-xres %d -yres %d", win_extra_mode[0], win_extra_mode[1]); setenv("DOW_ARGS", a, 1);
  }
}
static NSRect picture(NSRect b) { double k = MIN(b.size.width / gw, b.size.height / gh); return NSMakeRect((b.size.width - gw * k) / 2, (b.size.height - gh * k) / 2, gw * k, gh * k); }
static void on_main(void (^b)(void)) { if (NSThread.isMainThread) b(); else dispatch_sync(dispatch_get_main_queue(), b); }
void *win_layer(void) { if (!layer) layer = [CAMetalLayer layer]; return (__bridge void *)layer; }
void *win_begin(void *last) { return win_layer(); } void win_end(void) {}
void win_size(int *w, int *h) { *w = gw; *h = gh; }
void win_open(int w, int h, const char *title) {
  NSString *t = @(title);
  on_main(^{
    gw = w; gh = h; win_layer();
    if (!window) {
      if (getenv("DOW_SAVE_DIR")) { cloud_start(getenv("DOW_SAVE_DIR"), game->saves); atexit(cloud_sync_now); }
      [NSApplication sharedApplication]; [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular]; [NSApp finishLaunching];
      if (full()) { window = [[FullWindow alloc] initWithContentRect:screen_area() styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO]; [window setFrame:screen_area() display:NO];
        window.backgroundColor = NSColor.blackColor; layer.contentsGravity = kCAGravityResizeAspect; NSApp.presentationOptions = NSApplicationPresentationHideDock | NSApplicationPresentationHideMenuBar; }
      else window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, w, h) styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable backing:NSBackingStoreBuffered defer:NO];
      GameView *v = [GameView new]; v.wantsLayer = YES; window.contentView = v; window.acceptsMouseMovedEvents = YES; window.releasedWhenClosed = NO; if (!full()) [window center]; [window makeKeyAndOrderFront:nil]; [window makeFirstResponder:v]; [NSApp activate];
    } else if (!full()) [window setContentSize:NSMakeSize(w, h)];
    window.title = t; if (getenv("SOUND_MUTE")) window.title = [window.title stringByAppendingString:@" (sound muted for testing)"]; if (getenv("TRACE")) fprintf(stderr, "window number %ld\n", (long)window.windowNumber);
  });
}
static unsigned vkey(NSEvent *e) {
  switch (e.keyCode) { case 53: return 0x1b; case 36: case 76: return 0x0d; case 48: return 9; case 49: return 0x20; case 51: return 8; case 117: return 0x2e; case 123: return 0x25; case 126: return 0x26; case 124: return 0x27; case 125: return 0x28; case 115: return 0x24; case 119: return 0x23; case 116: return 0x21; case 121: return 0x22;
    case 122: return 0x70; case 120: return 0x71; case 99: return 0x72; case 118: return 0x73; case 96: return 0x74; case 97: return 0x75; case 98: return 0x76; case 100: return 0x77; case 101: return 0x78; case 109: return 0x79; case 103: return 0x7a; case 111: return 0x7b;
    case 27: return 0xbd; case 24: return 0xbb; case 33: return 0xdb; case 30: return 0xdd; case 41: return 0xba; case 39: return 0xde; case 50: return 0xc0; case 42: return 0xdc; case 43: return 0xbc; case 47: return 0xbe; case 44: return 0xbf; }
  NSString *s = e.charactersIgnoringModifiers.uppercaseString; unichar u = s.length ? [s characterAtIndex:0] : 0; return u < 128 && isalnum(u) ? u : 0;
}
void win_text(int on) { if (getenv("CONTROL")) fprintf(stderr, "[touch] text box at %d\n", on - 1); }
void win_pump(void) {
  if (!window || !NSThread.isMainThread) return;
  win_script(); win_control();
  @autoreleasepool {
    for (NSEvent *e; (e = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:nil inMode:NSDefaultRunLoopMode dequeue:YES]);) {
      NSRect b = picture(window.contentView.bounds); NSPoint p = e.locationInWindow; int x = (p.x - b.origin.x) * gw / b.size.width, y = (NSMaxY(b) - p.y) * gh / b.size.height; unsigned at = (x & 0xffff) | (unsigned)(y & 0xffff) << 16;
      static unsigned held; static int scripted = -1; if (scripted < 0) scripted = getenv("CONTROL") != 0; // scripted tests ignore the real mouse and keyboard
      int in = !scripted && e.window == window && NSPointInRect(p, b), dbl = e.type == NSEventTypeLeftMouseDown && e.clickCount == 2;
      switch (e.type) {
        case NSEventTypeMouseMoved: case NSEventTypeLeftMouseDragged: case NSEventTypeRightMouseDragged: case NSEventTypeOtherMouseDragged: if (in) user_post(0x200, held, at); break;
        case NSEventTypeLeftMouseDown: if (in) { held |= 1; user_post(dbl ? 0x203 : 0x201, held, at); } break; case NSEventTypeLeftMouseUp: if (held & 1) { held &= ~1u; user_post(0x202, held, at); } break;
        case NSEventTypeRightMouseDown: if (in) { held |= 2; user_post(0x204, held, at); } break; case NSEventTypeRightMouseUp: if (held & 2) { held &= ~2u; user_post(0x205, held, at); } break;
        case NSEventTypeScrollWheel: { int d = e.scrollingDeltaY > 0 ? 120 : e.scrollingDeltaY < 0 ? -120 : 0; if (in && d) user_post(0x20a, (unsigned)d << 16 | held, at); break; }
        case NSEventTypeKeyDown: { if (scripted) break; unsigned k = vkey(e); if (e.modifierFlags & NSEventModifierFlagCommand) { if (k == 'Q') user_post(0x10, 0, 0); break; } if (k) user_post(0x100, k, 1 | (unsigned)e.isARepeat << 30); NSString *s = e.characters; for (NSUInteger i = 0; i < s.length; i++) { unichar u = [s characterAtIndex:i]; if (u == 127) u = 8; if (u < 0xf700) user_post(0x102, u, 1); } break; }
        case NSEventTypeKeyUp: { if (scripted) break; unsigned k = vkey(e); if (k) user_post(0x101, k, 0xc0000001); break; }
        case NSEventTypeFlagsChanged: { if (scripted) break; static const struct { NSUInteger f; u_char k; } m[] = {{NSEventModifierFlagShift, 0x10}, {NSEventModifierFlagControl, 0x11}, {NSEventModifierFlagOption, 0x12}}; static NSUInteger was; for (int i = 0; i < 3; i++) if ((e.modifierFlags ^ was) & m[i].f) { if (e.modifierFlags & m[i].f) user_post(0x100, m[i].k, 1); else user_post(0x101, m[i].k, 0xc0000001); } was = e.modifierFlags; break; }
        default: break;
      }
      [NSApp sendEvent:e];
    }
    static BOOL shut; if (!window.visible && !window.miniaturized && !shut) { shut = YES; user_post(0x10, 0, 0); }
  }
}
