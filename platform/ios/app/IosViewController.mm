// The iOS view controller: a view whose layer is a CAMetalLayer, the CADisplayLink frame loop, UITouch -> finger events,
// hardware keys (UIPress), the on-screen keyboard (UIKeyInput, and its height from UIKeyboardWillChangeFrame / WillHide),
// layout (size, scale, safe area, orientation) and the orientations the game allows. Objective-C++ with ARC.
// WRITTEN, NOT COMPILED (no Mac here); never run on a device.
//
// Everything it learns goes to the pure backend (IosBackend.hpp, tested on Linux): PushTouch (IosTouch.hpp keeps the
// UITouch -> finger id table), PushLayout (IosDisplay.hpp turns points, scale and insets into pixels), PushKey / PushText.
//
// Written from Apple's documentation: UIView (+layerClass, contentScaleFactor, safeAreaInsets, layoutSubviews),
// CAMetalLayer (drawableSize), UIViewController (viewDidLayoutSubviews, viewSafeAreaInsetsDidChange,
// supportedInterfaceOrientations, prefersStatusBarHidden, prefersHomeIndicatorAutoHidden,
// preferredScreenEdgesDeferringSystemGestures, setNeedsUpdateOfSupportedInterfaceOrientations), UIResponder
// (touchesBegan / Moved / Ended / Cancelled:withEvent:, pressesBegan / Ended:withEvent:, canBecomeFirstResponder), UIKey
// (keyCode: a USB HID usage), UIKeyInput (hasText, insertText:, deleteBackward), UITextInputTraits (keyboardType,
// secureTextEntry, autocorrectionType, spellCheckingType, smartQuotesType, returnKeyType), reloadInputViews, NSNotificationCenter and
// UIKeyboardWillChangeFrameNotification / UIKeyboardWillHideNotification (UIKeyboardFrameEndUserInfoKey), UICoordinateSpace
// (convertRect:fromCoordinateSpace:), CADisplayLink
// (displayLinkWithTarget:selector:, preferredFrameRateRange, targetTimestamp, paused), UIWindowScene.interfaceOrientation.
// No other project's code.
#import <QuartzCore/CADisplayLink.h>
#import <QuartzCore/CAMetalLayer.h>
#import <UIKit/UIKit.h>

#include "IosAppleGlue.h"

@interface OkayMetalView : UIView
@end

@implementation OkayMetalView
+ (Class)layerClass { return [CAMetalLayer class]; }
@end

@implementation OkayViewController {
    CADisplayLink* _link;
    CFTimeInterval _last;
    BOOL _keyboard;
    int _kind;   // okay::mobile::KeyboardKind of the field that has the keyboard
}

- (void)loadView {
    OkayMetalView* v = [[OkayMetalView alloc] initWithFrame:[UIScreen mainScreen].bounds];
    v.multipleTouchEnabled = YES;
    v.contentScaleFactor = [UIScreen mainScreen].nativeScale;
    self.view = v;
    self.allowedOrientations = okay::mobile::AllowedOrientations();   // the project's allow-list (mobile::ApplyAtStart)
}

- (CAMetalLayer*)metalLayer { return (CAMetalLayer*)self.view.layer; }

// ---- frame loop -------------------------------------------------------------------------------------------------------
- (void)startFrames {
    if (!_link) {
        _link = [CADisplayLink displayLinkWithTarget:self selector:@selector(tick:)];
        [_link addToRunLoop:[NSRunLoop mainRunLoop] forMode:NSRunLoopCommonModes];
        _last = 0;
    }
    _link.paused = NO;
}
- (void)stopFrames { _link.paused = YES; _last = 0; }
- (void)setPreferredFps:(int)fps {
    if (!_link) return;
    const float maxFps = (float)[UIScreen mainScreen].maximumFramesPerSecond;
    const float want = fps > 0 ? (float)fps : maxFps;
    _link.preferredFrameRateRange = CAFrameRateRangeMake(want < 30 ? want : 30, want, want);
}
- (void)tick:(CADisplayLink*)link {
    const CFTimeInterval now = link.targetTimestamp;
    const double dt = _last > 0 ? now - _last : link.duration;
    _last = now;
    okay::ios::IosBackend* b = okay::ios::AppBackend();
    if (b) okay::ios::apple::PollGamepads(b);
    okay::ios::AppFrame(dt);
}

// ---- layout -------------------------------------------------------------------------------------------------------------
- (void)pushLayout {
    okay::ios::IosBackend* b = okay::ios::AppBackend();
    const CGSize sz = self.view.bounds.size;
    const CGFloat scale = self.view.contentScaleFactor;
    self.metalLayer.drawableSize = CGSizeMake(sz.width * scale, sz.height * scale);
    if (!b) return;
    const UIEdgeInsets in = self.view.safeAreaInsets;
    okay::ios::InsetsPt i; i.top = (float)in.top; i.left = (float)in.left; i.bottom = (float)in.bottom; i.right = (float)in.right;
    okay::mobile::Orientation o = b->Metrics().orientation;   // unknown (face up / down): keep the last one
    switch (self.view.window.windowScene.interfaceOrientation) {
        case UIInterfaceOrientationPortrait: o = okay::mobile::Orientation::Portrait; break;
        case UIInterfaceOrientationPortraitUpsideDown: o = okay::mobile::Orientation::PortraitUpsideDown; break;
        case UIInterfaceOrientationLandscapeLeft: o = okay::mobile::Orientation::LandscapeLeft; break;
        case UIInterfaceOrientationLandscapeRight: o = okay::mobile::Orientation::LandscapeRight; break;
        default: break;
    }
    b->PushLayout((float)sz.width, (float)sz.height, (float)scale, i, o);
}
- (void)viewDidLayoutSubviews { [super viewDidLayoutSubviews]; [self pushLayout]; }
- (void)viewDidLoad {
    [super viewDidLoad];
    // The on-screen keyboard's height, so the focused text field can scroll above it (IosBackend::PushKeyboard -> UICanvas).
    NSNotificationCenter* nc = [NSNotificationCenter defaultCenter];
    [nc addObserver:self selector:@selector(keyboardWillChange:) name:UIKeyboardWillChangeFrameNotification object:nil];
    [nc addObserver:self selector:@selector(keyboardWillHide:) name:UIKeyboardWillHideNotification object:nil];
}
- (void)dealloc { [[NSNotificationCenter defaultCenter] removeObserver:self]; }
- (void)viewSafeAreaInsetsDidChange { [super viewSafeAreaInsetsDidChange]; [self pushLayout]; }

- (UIInterfaceOrientationMask)supportedInterfaceOrientations {
    UIInterfaceOrientationMask m = 0;
    if (self.allowedOrientations & okay::mobile::kOrientPortrait) m |= UIInterfaceOrientationMaskPortrait;
    if (self.allowedOrientations & okay::mobile::kOrientPortraitUpsideDown) m |= UIInterfaceOrientationMaskPortraitUpsideDown;
    if (self.allowedOrientations & okay::mobile::kOrientLandscapeLeft) m |= UIInterfaceOrientationMaskLandscapeLeft;
    if (self.allowedOrientations & okay::mobile::kOrientLandscapeRight) m |= UIInterfaceOrientationMaskLandscapeRight;
    return m ? m : UIInterfaceOrientationMaskAll;
}
- (void)setAllowedOrientations:(uint32_t)bits {
    _allowedOrientations = bits;
    if (@available(iOS 16.0, *)) [self setNeedsUpdateOfSupportedInterfaceOrientations];
}
- (BOOL)prefersStatusBarHidden { return YES; }
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }
- (UIRectEdge)preferredScreenEdgesDeferringSystemGestures { return UIRectEdgeAll; }   // a game's edge swipes come first

// ---- touch --------------------------------------------------------------------------------------------------------------
- (void)feed:(NSSet<UITouch*>*)touches phase:(okay::ios::TouchPhase)ph {
    okay::ios::IosBackend* b = okay::ios::AppBackend();
    if (!b) return;
    for (UITouch* t in touches) {
        const CGPoint p = [t locationInView:self.view];
        b->PushTouch((std::uintptr_t)(__bridge void*)t, ph, (float)p.x, (float)p.y);
    }
}
- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event { (void)event; [self feed:touches phase:okay::ios::TouchPhase::Began]; }
- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event { (void)event; [self feed:touches phase:okay::ios::TouchPhase::Moved]; }
- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event { (void)event; [self feed:touches phase:okay::ios::TouchPhase::Ended]; }
- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event { (void)event; [self feed:touches phase:okay::ios::TouchPhase::Cancelled]; }

// ---- hardware keyboard (UIKey.keyCode is the USB HID usage, the numbering of platform::Key) ----
- (void)presses:(NSSet<UIPress*>*)presses down:(bool)down {
    okay::ios::IosBackend* b = okay::ios::AppBackend();
    if (!b) return;
    for (UIPress* p in presses) if (p.key) b->PushKey((int)p.key.keyCode, down);
}
- (void)pressesBegan:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)event { [self presses:presses down:true]; [super pressesBegan:presses withEvent:event]; }
- (void)pressesEnded:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)event { [self presses:presses down:false]; [super pressesEnded:presses withEvent:event]; }
- (void)pressesCancelled:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)event { [self presses:presses down:false]; [super pressesCancelled:presses withEvent:event]; }

// ---- on-screen keyboard ----
- (BOOL)canBecomeFirstResponder { return _keyboard; }
- (BOOL)showKeyboard:(BOOL)show {
    _keyboard = show;
    if (show) return [self becomeFirstResponder];
    [self resignFirstResponder];
    return YES;
}
// The keyboard's end frame (screen coordinates) in the view's coordinates; the part that covers the view's bottom (KeyboardCoverPt).
- (void)keyboardWillChange:(NSNotification*)note {
    okay::ios::IosBackend* b = okay::ios::AppBackend();
    NSValue* v = note.userInfo[UIKeyboardFrameEndUserInfoKey];
    if (!b || !v) return;
    UIScreen* screen = self.view.window.windowScene.screen ?: [UIScreen mainScreen];
    const CGRect r = [self.view convertRect:v.CGRectValue fromCoordinateSpace:screen.coordinateSpace];
    const CGRect bounds = self.view.bounds;
    b->PushKeyboard(okay::ios::KeyboardCoverPt((float)bounds.size.height, (float)(r.origin.y - bounds.origin.y), (float)r.size.height));
}
- (void)keyboardWillHide:(NSNotification*)note { (void)note; okay::ios::IosBackend* b = okay::ios::AppBackend(); if (b) b->PushKeyboard(0.0f); }
- (BOOL)hasText { return YES; }   // so deleteBackward always reaches the game
- (void)insertText:(NSString*)text {
    okay::ios::IosBackend* b = okay::ios::AppBackend();
    if (!b || !text) return;
    if ([text isEqualToString:@"\n"]) { b->PushKey((int)okay::platform::Key::Return, true); b->PushKey((int)okay::platform::Key::Return, false); return; }
    b->PushText(std::string([text UTF8String]));
}
- (void)deleteBackward { okay::ios::IosBackend* b = okay::ios::AppBackend(); if (b) b->PushBackspace(); }
// UITextInputTraits: what kind of keyboard, read when the view becomes the first responder (and on reloadInputViews).
// No autocorrection, capitals or spelling marks anywhere: the field's text is ours and is never shown to the keyboard.
- (void)setKeyboardKind:(int)kind {
    if (kind == _kind) return;
    _kind = kind;
    if (self.isFirstResponder) [self reloadInputViews];   // the keyboard that is up changes to the new kind
}
- (UIKeyboardType)keyboardType {
    switch ((okay::mobile::KeyboardKind)_kind) {
        case okay::mobile::KeyboardKind::Email: return UIKeyboardTypeEmailAddress;
        case okay::mobile::KeyboardKind::Number: return UIKeyboardTypeDecimalPad;
        default: return UIKeyboardTypeDefault;
    }
}
- (BOOL)isSecureTextEntry { return (okay::mobile::KeyboardKind)_kind == okay::mobile::KeyboardKind::Password; }
- (UITextAutocorrectionType)autocorrectionType { return UITextAutocorrectionTypeNo; }
- (UITextAutocapitalizationType)autocapitalizationType { return UITextAutocapitalizationTypeNone; }
- (UITextSpellCheckingType)spellCheckingType { return UITextSpellCheckingTypeNo; }
- (UITextSmartQuotesType)smartQuotesType { return UITextSmartQuotesTypeNo; }
- (UITextSmartDashesType)smartDashesType { return UITextSmartDashesTypeNo; }
- (UIReturnKeyType)returnKeyType { return UIReturnKeyDone; }

@end
