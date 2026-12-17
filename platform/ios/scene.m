// decks4all -- SPDX-License-Identifier: GPL-3.0-or-later
#import <UIKit/UIKit.h>
#include <arpa/inet.h>
#include <SDL2/SDL.h>

// The patched SDL window constructor uses the scene that started SDL_main.
UIWindowScene *decks4allScene;
@interface PlayerSceneDelegate : NSObject <UIWindowSceneDelegate>
@end

@implementation PlayerSceneDelegate
- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session
      options:(UISceneConnectionOptions *)options
{
    if (![scene isKindOfClass:UIWindowScene.class]) return;
    id<UIApplicationDelegate> delegate = UIApplication.sharedApplication.delegate;
    UIWindow *existing = delegate.window;
    decks4allScene = (UIWindowScene *)scene;
    if (existing) {
        existing.windowScene = decks4allScene;
        [existing makeKeyAndVisible];
        return;
    }
    NSFileManager *files = NSFileManager.defaultManager;
    NSURL *docs = [files URLsForDirectory:NSDocumentDirectory inDomains:NSUserDomainMask].firstObject;
    NSURL *music = [docs URLByAppendingPathComponent:@"Music" isDirectory:YES];
    [files createDirectoryAtURL:music withIntermediateDirectories:YES attributes:nil error:nil];
    setenv("OD2_MUSIC", music.fileSystemRepresentation, 1);
    setenv("OD2_FULLSCREEN", "1", 1);
    setenv("OD2_LOG_STDERR", "1", 1);
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_IDLE_TIMER_DISABLED, "1");
    SDL_SetHint(SDL_HINT_AUDIO_CATEGORY, "AVAudioSessionCategoryPlayback");
    // Run on the next run-loop turn so the scene can finish connecting.
    [(NSObject *)delegate performSelector:@selector(postFinishLaunch) withObject:nil afterDelay:0];
}
@end

static uint32_t peerAddress(NSString *text)
{
    text = [text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    struct in_addr ip;
    if (!text.length || inet_pton(AF_INET, text.UTF8String, &ip) != 1 ||
        ntohl(ip.s_addr) >= 0xe0000000u) return 0;
    return ip.s_addr;
}

// Keep the address editable so a DHCP change never requires rebuilding.
void ios_request_peer(void (*connect_to)(uint32_t))
{
    UIViewController *root = decks4allScene.keyWindow.rootViewController;
    if (root.presentedViewController) return;
    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    UIAlertController *prompt = [UIAlertController alertControllerWithTitle:@"Sync over Wi-Fi"
        message:@"Enter the IPv4 address of the host or other player on your Wi-Fi network."
        preferredStyle:UIAlertControllerStyleAlert];
    [prompt addTextFieldWithConfigurationHandler:^(UITextField *field) {
        field.keyboardType = UIKeyboardTypeNumbersAndPunctuation;
        field.autocorrectionType = UITextAutocorrectionTypeNo;
        field.placeholder = @"192.168.1.10";
        field.text = [defaults stringForKey:@"SyncPeerIPv4"];
        field.clearButtonMode = UITextFieldViewModeWhileEditing;
    }];
    __weak UITextField *field = prompt.textFields.firstObject;
    [prompt addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    UIAlertAction *connect = [UIAlertAction actionWithTitle:@"Connect" style:UIAlertActionStyleDefault
        handler:^(UIAlertAction *action) {
            uint32_t ip = peerAddress(field.text);
            if (!ip) return;
            [defaults setObject:field.text forKey:@"SyncPeerIPv4"];
            connect_to(ip);
        }];
    connect.enabled = peerAddress(field.text) != 0;
    [field addAction:[UIAction actionWithHandler:^(UIAction *action) {
        connect.enabled = peerAddress(field.text) != 0;
    }] forControlEvents:UIControlEventEditingChanged];
    [prompt addAction:connect];
    [root presentViewController:prompt animated:YES completion:nil];
}

// UIKit reports points. SDL's renderer viewport is in scaled logical units.
// Keep SDL's mouse and normalized finger mapping aligned with the safe area.
void ios_layout(SDL_Renderer *renderer, int w, int h)
{
    UIWindow *window = decks4allScene.keyWindow;
    CGRect safe = UIEdgeInsetsInsetRect(window.bounds, window.safeAreaInsets);
    if (safe.size.width <= 0 || safe.size.height <= 0) return;
    int ow, oh;
    if (SDL_GetRendererOutputSize(renderer, &ow, &oh) < 0 || !ow || !oh) return;
    float sx = ow / window.bounds.size.width, sy = oh / window.bounds.size.height;
    float scale = fminf(safe.size.width * sx / w, safe.size.height * sy / h);
    SDL_Rect viewport = { (int)lround(CGRectGetMidX(safe) * sx / scale - w * .5),
                          (int)lround(CGRectGetMidY(safe) * sy / scale - h * .5), w, h };
    SDL_RenderSetScale(renderer, scale, scale);
    SDL_RenderSetViewport(renderer, &viewport);
}
