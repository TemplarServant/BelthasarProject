// macOS bundle paths and first-launch game-data selection.
#import <AppKit/AppKit.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static NSString* const RomName = @"Chrono_Trigger_USA_SNES.sfc";

// The game reads only ct_assets.dat (docs/ROM.md, "The ROM-free runtime"); the ROM is optional, used when it is there
// (an older container made before the ROM-free runtime still needs it beside it).
static BOOL hasGameData(NSString* directory) {
    if (!directory.length) return NO;
    return [[NSFileManager defaultManager]
        isReadableFileAtPath:[directory stringByAppendingPathComponent:@"ct_assets.dat"]];
}

static void showError(NSString* message) {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    [NSApp activateIgnoringOtherApps:YES];
    NSAlert* alert = [[NSAlert alloc] init];
    alert.messageText = @"Belthasar could not start";
    alert.informativeText = message;
    [alert runModal];
}

static void defaultEnv(const char* key, NSString* path) {
    if (!getenv(key)) setenv(key, path.fileSystemRepresentation, 1);
}

// An argument that is a file or a folder of the player's own: where it is from is the folder the command was given in.
static BOOL isPath(char** argv, int i) {
    static const char* const ONE[] = { "--art-export", "--art-export-map", "--art-export-tech", "--art-check", "--pack-check",
        "--effects-export", "--texts-export", "--songs-export", "--sounds-where", "--pack-install" };
    if (i > 2 && !strcmp(argv[i - 2], "--pack-install")) return YES;   // (its second one)
    for (size_t k = 0; i > 1 && k < sizeof ONE / sizeof ONE[0]; k++) if (!strcmp(argv[i - 1], ONE[k])) return YES;
    return NO;
}

int CtMacConfigure(int* outArgc, char*** outArgv) {
    int argc = *outArgc;
    char** argv = *outArgv;
    @autoreleasepool {
        NSBundle* bundle = [NSBundle mainBundle];
        // Direct command-line builds retain all existing relative-path behavior.
        if (![bundle.bundlePath.pathExtension isEqualToString:@"app"]) return 0;
        NSString* support = [NSSearchPathForDirectoriesInDomains(
            NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject
            stringByAppendingPathComponent:@"BelthasarProject"];
        NSError* error = nil;
        if (![[NSFileManager defaultManager] createDirectoryAtPath:support
                withIntermediateDirectories:YES attributes:nil error:&error]) {
            showError(error.localizedDescription);
            return 1;
        }
        defaultEnv("CT_SRAM", [support stringByAppendingPathComponent:@"ct_sram.srm"]);
        defaultEnv("CT_SETTINGS", [support stringByAppendingPathComponent:@"ct_settings.ini"]);

        NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
        NSString* data = nil;
        if (getenv("CT_DATA_DIR")) {
            data = [NSString stringWithUTF8String:getenv("CT_DATA_DIR")];
            if (!hasGameData(data)) {
                showError(@"CT_DATA_DIR must contain ct_assets.dat.");
                return 1;
            }
        } else {
            NSArray* candidates = @[
                [bundle.resourcePath stringByAppendingPathComponent:@"GameData"],
                [support stringByAppendingPathComponent:@"GameData"],
                [defaults stringForKey:@"GameDataDirectory"] ?: @""];
            for (NSString* candidate in candidates) {
                if (hasGameData(candidate)) { data = candidate; break; }
            }
        }
        if (!data) {
            [NSApplication sharedApplication];
            [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
            [NSApp activateIgnoringOtherApps:YES];
            NSOpenPanel* panel = [NSOpenPanel openPanel];
            panel.title = @"Choose your Chrono Trigger game-data folder";
            panel.message = @"Choose the folder containing ct_assets.dat, generated from your ROM by "
                @"tools/setup.py.";
            panel.canChooseDirectories = YES;
            panel.canChooseFiles = NO;
            panel.allowsMultipleSelection = NO;
            if ([panel runModal] != NSModalResponseOK) return 2;
            data = panel.URL.path;
            if (!hasGameData(data)) {
                showError(@"This folder needs ct_assets.dat. "
                          @"Run tools/setup.py with your US ROM first (see docs/MACOS.md).");
                return 1;
            }
            [defaults setObject:data forKey:@"GameDataDirectory"];
        }
        if (!data.isAbsolutePath) {
            data = [[[NSFileManager defaultManager] currentDirectoryPath] stringByAppendingPathComponent:data];
        }
        NSString* rom = [data stringByAppendingPathComponent:RomName];
        if ([[NSFileManager defaultManager] isReadableFileAtPath:rom]) defaultEnv("CT_ROM", rom);
        // A player's launch runs in the support folder beside the saves, so what the game writes to its working
        // directory (F5's captures and ct_debug_log.txt) lands there: the game data may be inside the signed bundle,
        // which repackaging replaces. A launch with arguments keeps the game-data folder for the legacy loaders that
        // still use the canonical relative ROM filename.
        NSString* work = argc == 1 ? support : data;
        NSString* from = [[NSFileManager defaultManager] currentDirectoryPath];   // where the command line's folders are from
        if (chdir(work.fileSystemRepresentation) != 0) {
            showError([NSString stringWithFormat:@"Cannot open %@: %s", work, strerror(errno)]);
            return 1;
        }
        if (argc == 1 && !isatty(STDOUT_FILENO)) {
            NSString* log = [support stringByAppendingPathComponent:@"latest.log"];
            if (freopen(log.fileSystemRepresentation, "w", stdout)) dup2(STDOUT_FILENO, STDERR_FILENO);
        }
        char** args = calloc((size_t)argc + 4, sizeof(char*));
        if (!args) return 1;
        args[0] = argv[0];
        int count = 1;
        BOOL assetsGiven = NO;
        for (int i = 1; i < argc; i++) {
            if (!strcmp(argv[i], "--assets")) assetsGiven = YES;
            args[count++] = argv[i];
            // (an art pack's folder: seen from here it would be one inside the game data)
            if (isPath(argv, i) && argv[i][0] && argv[i][0] != '/') {
                args[count - 1] = strdup([from stringByAppendingPathComponent:@(argv[i])].fileSystemRepresentation);
                if (!args[count - 1]) { free(args); return 1; }
            }
        }
        if (!assetsGiven) {
            args[count++] = "--assets";
            args[count++] = strdup([data stringByAppendingPathComponent:@"ct_assets.dat"].fileSystemRepresentation);
            if (!args[count - 1]) { free(args); return 1; }
        }
        if (argc == 1) args[count++] = "--boot";
        *outArgc = count;
        *outArgv = args;
        return 0;
    }
}
