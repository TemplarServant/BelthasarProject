"""The Android app runs the game once a process, and nothing the player does with the phone ends it halfway.

The game's C statics are the process's, so a second SDL_main in one process posts its sound into the player the first one
freed (docs/ANDROID.md, "One game a process"). What keeps that from happening is in Java and in the manifest, which this
suite cannot run: this check reads the source for each piece. The behaviour itself was measured in an emulator.

The file screen installs packs too (docs/ANDROID.md, "Packs"), and the same is true of how it treats a player's own.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
APP = 'android/app/src/main/'
JAVA = APP + 'java/org/belthasar/ct/'


def read(path):
    with open(os.path.join(ROOT, path), encoding='utf-8') as f:
        return re.sub(r'/\*.*?\*/|(?<![:"])//[^\n]*', '', f.read(), flags=re.S)


def body(text, head):
    """The text between the braces of the first method whose declaration holds `head`."""
    i = text.index('{', text.index(head))
    depth = 0
    for j in range(i, len(text)):
        depth += (text[j] == '{') - (text[j] == '}')
        if depth == 0:
            return text[i + 1:j]
    raise ValueError(head)


def in_order(text, *parts):
    at = -1
    for p in parts:
        at = text.find(p, at + 1)
        if at < 0:
            return False
    return True


def main():
    game, setup, reopen = (read(JAVA + n + 'Activity.java') for n in ('Game', 'Setup', 'Reopen'))
    files, shortcut = read(JAVA + 'FilesActivity.java'), read(APP + 'res/xml/shortcuts.xml')
    manifest, native = read(APP + 'AndroidManifest.xml'), read('src/platform/android.c')
    activity = {m.group(1): m.group(0) for m in re.finditer(r'<activity\s+android:name="\.(\w+)".*?>', manifest, re.S)}
    kept = set(re.search(r'configChanges="([^"]*)"', activity['GameActivity']).group(1).split('|'))
    # every change a phone makes under a running game (android.R.attr.configChanges, but for the SIM card's and the font weight)
    needed = set('locale layoutDirection orientation uiMode screenLayout screenSize smallestScreenSize density fontScale colorMode '
                 'touchscreen keyboard keyboardHidden navigation'.split())
    create = body(setup, 'void onCreate')
    configure = body(native, 'int CtAndroidConfigure')
    work, keep, replace, tidy = (body(setup, h) for h in ('void work(', 'String keep(', 'String replace(', 'void tidy('))
    picked, pack = body(setup, 'void onActivityResult'), body(native, 'SetupActivity_packInstall')
    asks = [
        ('the process ends once the game has: main returned, then the activity gone',
         in_order(body(game, 'void onDestroy'), 'super.onDestroy()', 'endProcess()')
         and in_order(body(game, 'void finish()'), 'super.finish()', 'Looper.getMainLooper()', 'endProcess()')
         and 'killProcess' in body(game, 'void endProcess')),
        ('a message box main waits on is let go first',
         in_order(body(game, 'void onDestroy'), 'messageboxSelection.notifyAll()', 'super.onDestroy()')),
        ('the app opened in a process on its way out waits for a new one, before it looks at any file',
         'used = true' in body(game, 'void onCreate')
         and in_order(create, 'GameActivity.leaving(this)', 'reopen()', 'return', 'loadLibrary()')
         and in_order(body(setup, 'void reopen()'), 'ReopenActivity', 'myPid()', 'getClass()', 'finish()')
         and in_order(body(reopen, 'void run()'), 'running(pid)', 'postDelayed', 'return', 'NEXT')),
        ('the one that waits lives in another process', 'android:process=":' in activity['ReopenActivity']),
        ("the icon's shortcut opens the file screen with the data in place, in a task that is not the game's",
         'targetClass="org.belthasar.ct.FilesActivity"' in shortcut and 'android:resource="@xml/shortcuts"' in manifest
         and 'return true' in body(files, 'boolean asked()') and '!asked()' in create
         and 'android:taskAffinity="' in activity['FilesActivity']),
        ('with the game open it asks before the game is closed',
         in_order(create, 'asked() && GameActivity.open(this) != null', 'askToClose()', 'return', 'loadLibrary()')
         and in_order(body(setup, 'void askToClose()'), 'setPositiveButton', 'reopen()', 'finishAndRemoveTask()',
                      'setNegativeButton', 'startGame()', 'setOnCancelListener', 'startGame()')),
        ('a phone turned, split, or given another font or density keeps the game: %d changes' % len(needed), needed <= kept),
        ('a quit sent during the load is kept: the event queue comes before all else',
         configure.lstrip().startswith('SDL_InitSubSystem(SDL_INIT_EVENTS);')),
        ("picked files are copied and unpacked off the screen's thread, one piece of work at a time",
         in_order(picked, 'busy()', 'return', 'work(', 'keep(') and in_order(work, 'WORKER.execute', 'job.run(')
         and in_order(body(setup, 'void show()'), 'work(', 'replace(') and 'newSingleThreadExecutor()' in setup
         and len(re.findall(r'(?<!String )\b(?:keep|replace)\(', setup)) == 2),
        ('a .zip is known for a pack before its length is taken for a save\'s', 0 < keep.find('packIs(') < keep.find('fileName(')),
        ('a pack that is there is replaced only if the player says so, and comes back if the new one is not installed',
         'replace' not in keep and in_order(body(setup, 'void show()'), 'setPositiveButton("Replace"', 'setNegativeButton("Cancel"')
         and in_order(replace, 'now.renameTo(old)', 'return', 'packInstall(', 'PACK_INSTALLED', 'remove(old)', 'old.renameTo(now)')),
        ('what a stopped copy or installation left is put right when the app is opened, and never under one that is going on',
         in_order(create, 'if (!busy()) tidy(this)', 'startGame()') and in_order(tidy, '.renameTo(', 'PICKED', 'WORKER.execute')
         and re.search(r'finally\s*{\s*if \(!asked\) tmp\.delete\(\);', keep) is not None),
        ("a pack's name crosses to the game's code in UTF-8 bytes, never as JNI's own string",
         'native int packInstall(String path, byte[] said, String packs, byte[][] out)' in setup
         and 'GetByteArrayRegion' in pack and 'NewStringUTF' not in pack),
    ]
    bad = 0
    for what, ok in asks:
        bad += not ok
        print('android-process: %s: %s' % (what, 'yes' if ok else 'NO'))
    if needed - kept:
        print('android-process: the activity is destroyed on: ' + ' '.join(sorted(needed - kept)))
    print('android-process: ' + ('OK' if not bad else 'FAIL (%d)' % bad))
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
