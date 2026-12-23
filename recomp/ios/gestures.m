// Tests of the touch controls: plays made-up fingers into the real touch handlers, and captures the whole screen with its
// buttons. Only reached from the scripted input of control.c, which needs the CONTROL variable.
#import <UIKit/UIKit.h>
#include "window.h"
@interface Finger : UITouch { @public CGPoint at; UITouchPhase now; } @end
@implementation Finger
- (CGPoint)locationInView:(UIView *)v { return v ? [v convertPoint:at fromView:nil] : at; } - (UITouchPhase)phase { return now; }
@end
@interface Hand : UIEvent { @public NSMutableSet *all; } @end
@implementation Hand
- (NSSet<UITouch *> *)touchesForView:(UIView *)v { return all; } - (NSSet<UITouch *> *)allTouches { return all; }
@end
static void later(double s, void (^b)(void)) { dispatch_after(dispatch_time(DISPATCH_TIME_NOW, s * 1e9), dispatch_get_main_queue(), b); }
// G <fingers> <wait ms> <move ms> <x y x2 y2 of each finger, in points>; V <file> captures the screen; B <label> presses a button
extern void (*win_gesture)(const char *);
static void play(const char *line) {
  char kind = line[0]; NSString *rest = @(line + 2);
  dispatch_async(dispatch_get_main_queue(), ^{
    UIWindow *w = nil; for (UIWindowScene *s in UIApplication.sharedApplication.connectedScenes) if ([s isKindOfClass:UIWindowScene.class]) for (UIWindow *x in s.windows) if (!w && x.rootViewController.view.subviews.count) w = x; UIView *root = w.rootViewController.view, *game = root.subviews[0];
    if (kind == 'V') { UIGraphicsImageRenderer *r = [[UIGraphicsImageRenderer alloc] initWithBounds:root.bounds]; NSData *d = [r PNGDataWithActions:^(UIGraphicsImageRendererContext *c) { [root drawViewHierarchyInRect:root.bounds afterScreenUpdates:NO]; }]; [d writeToFile:rest atomically:YES]; UIEdgeInsets i = root.safeAreaInsets; fprintf(stderr, "[touch] insets %.0f %.0f, orientation %ld, typing %d, game at %s\n", i.left, i.right, (long)w.windowScene.effectiveGeometry.interfaceOrientation, game.isFirstResponder, NSStringFromCGRect(game.frame).UTF8String); return; }
    if (kind == 'B') { for (UIView *v in root.subviews) if ([v isKindOfClass:UIStackView.class]) for (UIControl *b in ((UIStackView *)v).arrangedSubviews) if ([b.accessibilityLabel hasPrefix:rest]) [b sendActionsForControlEvents:UIControlEventPrimaryActionTriggered]; return; }
    NSArray *n = [rest componentsSeparatedByString:@" "]; int count = [n[0] intValue]; double wait = [n[1] doubleValue] / 1000, move = [n[2] doubleValue] / 1000; if (n.count < 3 + 4 * count) return;
    Hand *h = [Hand alloc]; h->all = [NSMutableSet new]; NSMutableArray<Finger *> *f = [NSMutableArray new];
    for (int i = 0; i < count; i++) { Finger *t = [Finger new]; t->at = CGPointMake([n[3 + 4 * i] doubleValue], [n[4 + 4 * i] doubleValue]); t->now = UITouchPhaseBegan; [f addObject:t]; [h->all addObject:t]; [game touchesBegan:[NSSet setWithObject:t] withEvent:h]; }
    int steps = move * 60; for (int k = 1; k <= steps; k++) later(wait + k / 60., ^{ for (int i = 0; i < count; i++) { double x = [n[3 + 4 * i] doubleValue], y = [n[4 + 4 * i] doubleValue], q = (double)k / steps; f[i]->now = UITouchPhaseMoved; f[i]->at = CGPointMake(x + ([n[5 + 4 * i] doubleValue] - x) * q, y + ([n[6 + 4 * i] doubleValue] - y) * q); } [game touchesMoved:h->all withEvent:h]; });
    later(wait + move + .02, ^{ for (Finger *t in f) { t->now = UITouchPhaseEnded; [game touchesEnded:[NSSet setWithObject:t] withEvent:h]; } });
  });
}
__attribute__((constructor)) static void set(void) { win_gesture = play; }
