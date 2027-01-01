// X32 Emulator.app: a small window around tools/run_x32_mac.sh, which does the real work.
// Built by tools/build_mac_app.sh.
//
// Everything it keeps is in ~/Library/Application Support/X32 Emulator: a copy of the firmware
// file, one SD card image per firmware version, and the logs.
//
// Settings of run_x32_mac.sh that have no control in the window can be set from Terminal:
//   defaults write org.x32emu.console Environment -dict CARD_BUFFER 1024
#import <AVFoundation/AVFoundation.h>
#import <Cocoa/Cocoa.h>
#import <CoreAudio/CoreAudio.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <csignal>
#include <cstring>

#include <sys/sysctl.h>

static NSString* const kNoInput = @"None";
static NSString* const kTones = @"Test tones";
static NSString* const kMonitor = @"Monitor bus (follows solo)";
static NSString* const kMain = @"Main LR bus";

// Names of the audio devices that have inputs.
static NSArray<NSString*>* InputDevices() {
    NSMutableArray* names = [NSMutableArray array];
    AudioObjectPropertyAddress a{kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal,
                                 kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &a, 0, nullptr, &size) != noErr)
        return names;
    NSMutableData* ids = [NSMutableData dataWithLength:size];
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, nullptr, &size,
                                   ids.mutableBytes) != noErr)
        return names;
    const auto* dev = static_cast<const AudioObjectID*>(ids.bytes);
    for (UInt32 i = 0; i < size / sizeof(AudioObjectID); ++i) {
        a = {kAudioDevicePropertyStreams, kAudioObjectPropertyScopeInput,
             kAudioObjectPropertyElementMain};
        UInt32 streams = 0;
        if (AudioObjectGetPropertyDataSize(dev[i], &a, 0, nullptr, &streams) != noErr || !streams)
            continue;
        a = {kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal,
             kAudioObjectPropertyElementMain};
        CFStringRef name = nullptr;
        UInt32 n = sizeof(name);
        if (AudioObjectGetPropertyData(dev[i], &a, 0, nullptr, &n, &name) == noErr && name)
            [names addObject:CFBridgingRelease(name)];
    }
    return names;
}

@interface App : NSObject <NSApplicationDelegate, NSWindowDelegate, NSMenuItemValidation>
@end

@implementation App {
    NSWindow* window_;
    NSTextField* status_;
    NSTextField* firmware_;
    NSPopUpButton* input_;
    NSPopUpButton* output_;
    NSPopUpButton* model_;
    NSButton* choose_;
    NSButton* panel_;
    NSButton* start_;
    NSURL* dir_;      // Application Support/X32 Emulator
    NSTask* task_;    // the script, when this copy of the app started it
    pid_t pid_;       // the script, or 0
    BOOL ready_, stopping_, quitting_;
    id activity_;
}

// --- files ---

- (NSURL*)file:(NSString*)name { return [dir_ URLByAppendingPathComponent:name]; }
- (NSURL*)logURL { return [self file:@"emulator.log"]; }
- (NSURL*)pidURL { return [self file:@"emulator.pid"]; }

- (NSURL*)firmwareURL {
    NSString* name = [NSUserDefaults.standardUserDefaults stringForKey:@"Firmware"];
    if (!name.length) return nil;
    NSURL* url = [[self file:@"firmware"] URLByAppendingPathComponent:name];
    return [NSFileManager.defaultManager fileExistsAtPath:url.path] ? url : nil;
}

// The card holds the firmware's own files too, so each version gets its own.
- (NSURL*)sdURL {
    NSString* stem = self.firmwareURL.lastPathComponent.stringByDeletingPathExtension;
    return [[self file:@"sd"] URLByAppendingPathComponent:[stem stringByAppendingString:@".img"]];
}

// --- window ---

- (void)applicationDidFinishLaunching:(NSNotification*)n {
    NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
    [d registerDefaults:@{@"Input" : kNoInput, @"Output" : @"monitor", @"Model" : @"M32",
                           @"ShowConsole" : @YES}];
    NSString* custom = [d stringForKey:@"SupportDir"];
    dir_ = custom ? [NSURL fileURLWithPath:custom isDirectory:YES]
                  : [[NSFileManager.defaultManager URLsForDirectory:NSApplicationSupportDirectory
                                                          inDomains:NSUserDomainMask].firstObject
                        URLByAppendingPathComponent:@"X32 Emulator"];
    for (NSString* sub in @[ @"firmware", @"sd" ])
        [NSFileManager.defaultManager createDirectoryAtURL:[self file:sub]
                               withIntermediateDirectories:YES attributes:nil error:nil];
    [self buildMenu];
    [self buildWindow];
    // In the common modes, so that it also runs while the app waits to quit.
    [NSRunLoop.mainRunLoop addTimer:[NSTimer timerWithTimeInterval:0.5 target:self
                                                          selector:@selector(poll)
                                                          userInfo:nil repeats:YES]
                            forMode:NSRunLoopCommonModes];
    [self adopt];
    if (!pid_ && self.firmwareURL) [self start:nil];
    [self refresh];
}

- (void)buildMenu {
    NSMenu* bar = [NSMenu new];
    NSMenu* app = [NSMenu new];
    [app addItemWithTitle:@"About X32 Emulator" action:@selector(orderFrontStandardAboutPanel:)
            keyEquivalent:@""];
    [app addItem:NSMenuItem.separatorItem];
    [app addItemWithTitle:@"Hide X32 Emulator" action:@selector(hide:) keyEquivalent:@"h"];
    [app addItemWithTitle:@"Quit X32 Emulator" action:@selector(terminate:) keyEquivalent:@"q"];
    NSMenu* file = [[NSMenu alloc] initWithTitle:@"File"];
    [file addItemWithTitle:@"Choose Firmware…" action:@selector(chooseFirmware:) keyEquivalent:@"o"];
    [file addItemWithTitle:@"Import SD Card…" action:@selector(importCard:) keyEquivalent:@""];
    [file addItem:NSMenuItem.separatorItem];
    [file addItemWithTitle:@"Show Files in Finder" action:@selector(showFiles:) keyEquivalent:@""];
    [file addItemWithTitle:@"Show Log" action:@selector(showLog:) keyEquivalent:@"l"];
    for (NSMenu* m in @[ app, file ]) {
        NSMenuItem* item = [NSMenuItem new];
        item.submenu = m;
        [bar addItem:item];
    }
    NSApp.mainMenu = bar;
}

- (NSPopUpButton*)popup:(NSArray<NSString*>*)titles selected:(NSString*)title {
    NSPopUpButton* p = [NSPopUpButton new];
    // Keep a device that is unplugged now: starting then says what is wrong.
    if (![titles containsObject:title]) titles = [titles arrayByAddingObject:title];
    for (NSString* t in titles) {  // the menu itself, since addItemWithTitle: drops duplicates
        [p.menu addItem:[[NSMenuItem alloc] initWithTitle:t action:nil keyEquivalent:@""]];
    }
    [p selectItemWithTitle:title];
    p.target = self;
    p.action = @selector(save:);
    return p;
}

- (void)buildWindow {
    NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
    status_ = [NSTextField wrappingLabelWithString:@""];
    firmware_ = [NSTextField labelWithString:@""];
    firmware_.lineBreakMode = NSLineBreakByTruncatingMiddle;
    [firmware_ setContentCompressionResistancePriority:1
                                        forOrientation:NSLayoutConstraintOrientationHorizontal];
    choose_ = [NSButton buttonWithTitle:@"Choose…" target:self action:@selector(chooseFirmware:)];
    input_ = [self popup:[@[ kNoInput, kTones ] arrayByAddingObjectsFromArray:InputDevices()]
                selected:[d stringForKey:@"Input"]];
    output_ = [self popup:@[ kMonitor, kMain ]
                 selected:[[d stringForKey:@"Output"] isEqual:@"main"] ? kMain : kMonitor];
    model_ = [self popup:@[ @"M32", @"X32" ] selected:[d stringForKey:@"Model"]];
    panel_ = [NSButton checkboxWithTitle:@"Show the console window" target:self
                                  action:@selector(save:)];
    panel_.state = [d boolForKey:@"ShowConsole"] ? NSControlStateValueOn : NSControlStateValueOff;
    start_ = [NSButton buttonWithTitle:@"Start" target:self action:@selector(startStop:)];
    start_.keyEquivalent = @"\r";

    NSStackView* fw = [NSStackView stackViewWithViews:@[ firmware_, choose_ ]];
    NSGridView* grid = [NSGridView gridViewWithViews:@[
        @[ [NSTextField labelWithString:@"Firmware:"], fw ],
        @[ [NSTextField labelWithString:@"Card inputs from:"], input_ ],
        @[ [NSTextField labelWithString:@"Listen to:"], output_ ],
        @[ [NSTextField labelWithString:@"Console:"], model_ ],
        @[ NSGridCell.emptyContentView, panel_ ],
    ]];
    grid.rowAlignment = NSGridRowAlignmentFirstBaseline;
    [grid columnAtIndex:0].xPlacement = NSGridCellPlacementTrailing;
    NSStackView* all = [NSStackView stackViewWithViews:@[ status_, grid, start_ ]];
    all.orientation = NSUserInterfaceLayoutOrientationVertical;
    all.alignment = NSLayoutAttributeLeading;
    all.spacing = 16;
    all.edgeInsets = NSEdgeInsetsMake(20, 20, 20, 20);
    [all.widthAnchor constraintEqualToConstant:460].active = YES;
    [grid.widthAnchor constraintEqualToConstant:420].active = YES;
    [status_.widthAnchor constraintEqualToConstant:420].active = YES;
    [status_.heightAnchor constraintGreaterThanOrEqualToConstant:50].active = YES;

    window_ = [[NSWindow alloc]
        initWithContentRect:NSMakeRect(0, 0, 460, 310)
                  styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                            NSWindowStyleMaskMiniaturizable
                    backing:NSBackingStoreBuffered defer:NO];
    window_.title = @"X32 Emulator";
    window_.releasedWhenClosed = NO;
    window_.delegate = self;
    window_.contentView = all;
    [window_ center];
    [window_ makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
}

- (void)refresh {
    firmware_.stringValue = self.firmwareURL.lastPathComponent ?: @"none chosen";
    for (NSControl* c in @[ choose_, input_, output_, model_, panel_ ]) c.enabled = !pid_;
    start_.title = pid_ ? @"Stop" : @"Start";
    start_.enabled = !stopping_ && (pid_ || self.firmwareURL);
    if (!pid_ && !status_.stringValue.length)
        status_.stringValue = self.firmwareURL
            ? @"Stopped."
            : @"Choose the console's firmware file (.update) to begin. It is not included; "
              @"download it from Behringer or Midas.";
}

// The bus that goes to the Mac's sound output, as OUT_TAP names it.
- (NSString*)outputTap { return [output_.titleOfSelectedItem isEqual:kMain] ? @"main" : @"monitor"; }

- (void)save:(id)sender {
    NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
    [d setObject:input_.titleOfSelectedItem forKey:@"Input"];
    [d setObject:self.outputTap forKey:@"Output"];
    [d setObject:model_.titleOfSelectedItem forKey:@"Model"];
    [d setBool:panel_.state == NSControlStateValueOn forKey:@"ShowConsole"];
}

- (void)alert:(NSString*)title info:(NSString*)info {
    NSAlert* a = [NSAlert new];
    a.messageText = title;
    a.informativeText = info ?: @"";
    [a runModal];
}

// --- menu actions ---

- (BOOL)validateMenuItem:(NSMenuItem*)item {
    if (item.action == @selector(chooseFirmware:)) return !pid_;
    if (item.action == @selector(importCard:)) return !pid_ && self.firmwareURL;
    return YES;
}

- (NSURL*)pick:(NSString*)extension message:(NSString*)message {
    NSOpenPanel* p = [NSOpenPanel openPanel];
    p.message = message;
    if (UTType* t = [UTType typeWithFilenameExtension:extension]) p.allowedContentTypes = @[ t ];
    return [p runModal] == NSModalResponseOK ? p.URL : nil;
}

// Copies a file into place; a file already there is kept under a new name.
- (BOOL)copy:(NSURL*)from to:(NSURL*)to {
    NSFileManager* fm = NSFileManager.defaultManager;
    if ([from.URLByResolvingSymlinksInPath isEqual:to.URLByResolvingSymlinksInPath]) return YES;
    NSError* e = nil;
    NSURL* tmp = [to URLByAppendingPathExtension:@"tmp"];
    [fm removeItemAtURL:tmp error:nil];
    BOOL ok = [fm copyItemAtURL:from toURL:tmp error:&e];
    if (ok && [fm fileExistsAtPath:to.path]) {
        NSDateFormatter* f = [NSDateFormatter new];
        f.dateFormat = @"yyyyMMdd-HHmmss";
        ok = [fm moveItemAtURL:to
                         toURL:[to URLByAppendingPathExtension:[f stringFromDate:NSDate.date]]
                         error:&e];
    }
    ok = ok && [fm moveItemAtURL:tmp toURL:to error:&e];
    if (!ok) [self alert:@"Could not copy the file" info:e.localizedDescription];
    return ok;
}

- (void)chooseFirmware:(id)sender {
    NSURL* from = [self pick:@"update" message:@"Choose the console's firmware file"];
    if (!from) return;
    NSURL* to = [[self file:@"firmware"] URLByAppendingPathComponent:from.lastPathComponent];
    if (![NSFileManager.defaultManager contentsEqualAtPath:from.path andPath:to.path] &&
        ![self copy:from to:to])
        return;
    [NSUserDefaults.standardUserDefaults setObject:from.lastPathComponent forKey:@"Firmware"];
    status_.stringValue = @"";
    [self refresh];
}

- (void)importCard:(id)sender {
    NSURL* from = [self pick:@"img" message:@"Choose an SD card image made for this firmware. "
                                            @"It is copied; the original stays as it is."];
    if (from && [self copy:from to:self.sdURL]) status_.stringValue = @"SD card imported.";
}

- (void)showFiles:(id)sender { [NSWorkspace.sharedWorkspace openURL:dir_]; }
- (void)showLog:(id)sender { [NSWorkspace.sharedWorkspace openURL:self.logURL]; }

// --- running ---

- (void)startStop:(id)sender { pid_ ? [self stop] : [self start:sender]; }

- (void)start:(id)sender {
    NSTask* tools = [NSTask new];  // the engine compiles the console's DSP code as it runs
    tools.executableURL = [NSURL fileURLWithPath:@"/usr/bin/xcode-select"];
    tools.arguments = @[ @"-p" ];
    tools.standardOutput = tools.standardError = NSFileHandle.fileHandleWithNullDevice;
    if ([tools launchAndReturnError:nil]) [tools waitUntilExit];
    if (tools.terminationStatus != 0) {
        status_.stringValue = @"Apple's command line tools are needed. In Terminal, run "
                              @"“xcode-select --install”, then press Start.";
        return;
    }
    NSString* input = input_.titleOfSelectedItem;
    if ([input isEqual:kNoInput] || [input isEqual:kTones]) return [self launch];
    // macOS counts every audio input, BlackHole included, as a microphone.
    start_.enabled = NO;
    [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio completionHandler:^(BOOL ok) {
        dispatch_async(dispatch_get_main_queue(), ^{
            if (ok) return [self launch];
            self->status_.stringValue =
                @"The card inputs need microphone access. Allow X32 Emulator under System "
                @"Settings > Privacy & Security > Microphone, then press Start.";
            [self refresh];
        });
    }];
}

- (void)launch {
    if (pid_ || quitting_) return;
    NSURL* res = [NSBundle.mainBundle.resourceURL URLByAppendingPathComponent:@"emulator"];
    NSString* helpers =
        [NSBundle.mainBundle.bundlePath stringByAppendingPathComponent:@"Contents/Helpers"];
    NSMutableDictionary* env = [NSProcessInfo.processInfo.environment mutableCopy];
    env[@"PATH"] = @"/usr/bin:/bin:/usr/sbin:/sbin";
    env[@"BUILD"] = helpers;
    env[@"QEMU"] = [helpers stringByAppendingPathComponent:@"qemu-system-arm"];
    env[@"FIRMWARE"] = self.firmwareURL.path;
    env[@"SD"] = self.sdURL.path;
    env[@"OUT_TAP"] = self.outputTap;
    env[@"MODEL"] = model_.titleOfSelectedItem;
    env[@"STATS"] = [self file:@"engine_stats.txt"].path;
    NSString* input = input_.titleOfSelectedItem;
    env[@"CARD"] = [input isEqual:kNoInput] ? @"" : [input isEqual:kTones] ? @"tones" : input;
    NSDictionary* extra = [NSUserDefaults.standardUserDefaults dictionaryForKey:@"Environment"];
    for (NSString* k in extra) env[k] = [extra[k] description];

    // A file, not a pipe: should this app crash, the script can still write and save.
    [NSData.data writeToURL:self.logURL atomically:NO];
    NSFileHandle* log = [NSFileHandle fileHandleForWritingToURL:self.logURL error:nil];
    task_ = [NSTask new];
    task_.executableURL = [NSURL fileURLWithPath:@"/bin/sh"];
    NSMutableArray* args = [NSMutableArray
        arrayWithObject:[res URLByAppendingPathComponent:@"tools/run_x32_mac.sh"].path];
    if (panel_.state != NSControlStateValueOn) [args addObject:@"--no-panel"];
    task_.arguments = args;
    task_.environment = env;
    task_.standardInput = NSFileHandle.fileHandleWithNullDevice;
    task_.standardOutput = task_.standardError = log ?: NSFileHandle.fileHandleWithNullDevice;
    __weak App* weak = self;
    task_.terminationHandler = ^(NSTask* t) {
        dispatch_async(dispatch_get_main_queue(), ^{ [weak ended]; });
    };
    NSError* e = nil;
    if (![task_ launchAndReturnError:&e]) {
        task_ = nil;
        status_.stringValue = e.localizedDescription;
        return [self refresh];
    }
    pid_ = task_.processIdentifier;
    [@(pid_).stringValue writeToURL:self.pidURL atomically:YES encoding:NSUTF8StringEncoding
                              error:nil];
    [self started];
}

// After a crash or a force quit the emulator is still running: take it over.
- (void)adopt {
    NSString* s = [NSString stringWithContentsOfURL:self.pidURL encoding:NSUTF8StringEncoding
                                              error:nil];
    if (s.intValue <= 1) return;
    // The number may belong to another program by now, so look at its arguments.
    int name[] = {CTL_KERN, KERN_PROCARGS2, s.intValue};
    char args[16384];
    size_t size = sizeof(args);
    static const char kScript[] = "/run_x32_mac.sh";
    if (sysctl(name, 3, args, &size, nullptr, 0) != 0 ||
        !memmem(args, size, kScript, sizeof(kScript) - 1))
        return;
    pid_ = s.intValue;
    [self started];
}

- (void)started {
    ready_ = stopping_ = NO;
    status_.stringValue = @"Starting…";
    // No App Nap and no idle sleep while the console runs.
    activity_ = [NSProcessInfo.processInfo
        beginActivityWithOptions:NSActivityUserInitiated | NSActivityLatencyCritical
                          reason:@"The console is running"];
    [self refresh];
}

- (NSString*)logLineWith:(NSString*)text {
    NSString* log = [NSString stringWithContentsOfURL:self.logURL encoding:NSUTF8StringEncoding
                                                error:nil];
    for (NSString* line in [log componentsSeparatedByString:@"\n"].reverseObjectEnumerator)
        if ([line containsString:text]) return line;
    return nil;
}

- (void)poll {
    if (!pid_) return;
    if (!task_ && kill(pid_, 0) != 0) return [self ended];
    if (!ready_ && !stopping_ && [self logLineWith:@" running (screen on "]) {
        ready_ = YES;
        NSString* port = [NSUserDefaults.standardUserDefaults
                             dictionaryForKey:@"Environment"][@"OSC_PORT"] ?: @"10023";
        status_.stringValue = [NSString stringWithFormat:
            @"Running. The console needs about 45 seconds to start, with its main fader down.\n"
            @"Connect M32-Edit or X32-Edit to 127.0.0.1 (port %@).", port];
    }
}

- (void)stop {
    if (!pid_ || stopping_) return;
    stopping_ = YES;
    status_.stringValue = @"Saving the console's settings…";
    kill(pid_, SIGTERM);  // the script saves, then ends everything it started
    [self refresh];
}

- (void)ended {
    NSString* error = [self logLineWith:@"error: "];
    status_.stringValue = stopping_ ? @"Stopped. The console's settings are saved."
                          : error   ? error
                                    : @"The emulator stopped by itself. See File > Show Log.";
    task_ = nil;
    pid_ = 0;
    stopping_ = ready_ = NO;
    [NSFileManager.defaultManager removeItemAtURL:self.pidURL error:nil];
    if (activity_) [NSProcessInfo.processInfo endActivity:activity_];
    activity_ = nil;
    if (quitting_) [NSApp replyToApplicationShouldTerminate:YES];
    [self refresh];
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)app { return YES; }

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)app {
    if (!pid_) return NSTerminateNow;
    quitting_ = YES;
    [window_ makeKeyAndOrderFront:nil];
    [self stop];
    return NSTerminateLater;
}

@end

int main() {
    @autoreleasepool {
        static App* delegate = [App new];
        NSApplication.sharedApplication.delegate = delegate;
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        [NSApp run];
    }
}
