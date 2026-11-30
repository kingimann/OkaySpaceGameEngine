// The iOS app delegate and window scene delegate: UIKit's lifecycle callbacks become IosLifecycle events
// (IosLifecycle.hpp maps them to focus, pause / resume, frames on / off, save, low memory, quit). Objective-C++ with ARC.
// WRITTEN, NOT COMPILED (no Mac here); never run on a device.
//
// The scene's class name is the one IosInfoPlist.hpp writes into UIApplicationSceneManifest (kSceneDelegateClass).
// Written from Apple's UIKit documentation: UIApplicationDelegate (application:didFinishLaunchingWithOptions:,
// application:configurationForConnectingSceneSession:options:, applicationDidReceiveMemoryWarning:,
// applicationWillTerminate:), UIWindowSceneDelegate / UISceneDelegate (scene:willConnectToSession:options:,
// sceneDidBecomeActive:, sceneWillResignActive:, sceneWillEnterForeground:, sceneDidEnterBackground:,
// sceneDidDisconnect:), UIWindow initWithWindowScene:, "Managing your app's life cycle". No other project's code.
#import <UIKit/UIKit.h>

#include "IosAppleGlue.h"

@interface OkayAppDelegate : UIResponder <UIApplicationDelegate>
@end

@interface OkaySceneDelegate : UIResponder <UIWindowSceneDelegate>
@property(strong, nonatomic) UIWindow* window;
@end

@implementation OkayAppDelegate

- (BOOL)application:(UIApplication*)application didFinishLaunchingWithOptions:(NSDictionary*)launchOptions {
    (void)application; (void)launchOptions;
    return YES;
}

- (UISceneConfiguration*)application:(UIApplication*)application
    configurationForConnectingSceneSession:(UISceneSession*)session
                                   options:(UISceneConnectionOptions*)options {
    (void)application; (void)options;
    UISceneConfiguration* c = [[UISceneConfiguration alloc] initWithName:@"Default Configuration" sessionRole:session.role];
    c.delegateClass = [OkaySceneDelegate class];
    return c;
}

- (void)applicationDidReceiveMemoryWarning:(UIApplication*)application {
    (void)application;
    okay::ios::AppLifecycle(okay::ios::UiEvent::MemoryWarning);
}

- (void)applicationWillTerminate:(UIApplication*)application {
    (void)application;
    okay::ios::AppLifecycle(okay::ios::UiEvent::WillTerminate);
}

@end

@implementation OkaySceneDelegate

- (void)scene:(UIScene*)scene willConnectToSession:(UISceneSession*)session options:(UISceneConnectionOptions*)options {
    (void)session; (void)options;
    if (![scene isKindOfClass:[UIWindowScene class]]) return;
    UIWindowScene* ws = (UIWindowScene*)scene;
    okay::ios::AppLifecycle(okay::ios::UiEvent::SceneWillConnect);   // first, so the backend exists for the first layout
    self.window = [[UIWindow alloc] initWithWindowScene:ws];
    OkayViewController* vc = [[OkayViewController alloc] init];
    self.window.rootViewController = vc;
    [self.window makeKeyAndVisible];
    [vc loadViewIfNeeded];
    if (!okay::ios::AppStart((__bridge void*)[vc metalLayer], (__bridge void*)vc))
        NSLog(@"OkaySpace: the game did not start (see the log above)");
}

- (void)sceneWillEnterForeground:(UIScene*)scene { (void)scene; okay::ios::AppLifecycle(okay::ios::UiEvent::SceneWillEnterForeground); }
- (void)sceneDidBecomeActive:(UIScene*)scene { (void)scene; okay::ios::AppLifecycle(okay::ios::UiEvent::SceneDidBecomeActive); }
- (void)sceneWillResignActive:(UIScene*)scene { (void)scene; okay::ios::AppLifecycle(okay::ios::UiEvent::SceneWillResignActive); }
- (void)sceneDidEnterBackground:(UIScene*)scene { (void)scene; okay::ios::AppLifecycle(okay::ios::UiEvent::SceneDidEnterBackground); }
- (void)sceneDidDisconnect:(UIScene*)scene { (void)scene; okay::ios::AppLifecycle(okay::ios::UiEvent::SceneDidDisconnect); }

@end

namespace okay::ios {

int RunApp(int argc, char** argv) {
    @autoreleasepool {
        return UIApplicationMain(argc, argv, nil, NSStringFromClass([OkayAppDelegate class]));
    }
}

} // namespace okay::ios
