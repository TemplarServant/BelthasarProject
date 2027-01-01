package org.belthasar.ct;

import android.app.ActivityManager;
import android.content.ComponentName;
import android.content.Context;
import android.os.Build;
import android.os.Bundle;
import android.os.Looper;
import android.os.Process;

import org.libsdl.app.SDLActivity;

// SDL's activity, running libmain.so's SDL_main (src/app/field.c's main). Its data folder is getExternalFilesDir(null),
// where SetupActivity put the player's files (src/platform/android.c reads the same folder).
public class GameActivity extends SDLActivity {
    static final String[] LIBRARIES = { "SDL2", "main" };    // (SetupActivity loads them too, for the files' checks)

    @Override
    protected String[] getLibraries() {
        return LIBRARIES;
    }

    // One process runs the game once. Its C statics (the sound's sinks, the battery's copy, the scene's caches) are the
    // process's: a second SDL_main in it posted its first load's sound into the first one's freed player and crashed. So
    // the process ends with the game, after main has returned: the save and the options are written on main's own thread.

    private static boolean used;                                 // this process has run the game
    @Override
    protected void onCreate(Bundle saved) {
        used = true;
        super.onCreate(saved);
    }

    // This process is a game's that is on its way out: used, and no task of the app holds the game any more. (Opened again
    // within half a second of being swiped away, the app starts in the old process, and would end with it.)
    static boolean leaving(Context c) {
        return used && Build.VERSION.SDK_INT >= 23 && open(c) == null;   // (Android 5 does not say what a task holds)
    }

    // The task of the game this process is running, or null.
    static ActivityManager.AppTask open(Context c) {
        if (!used || Build.VERSION.SDK_INT < 23) return null;
        for (ActivityManager.AppTask t : ((ActivityManager) c.getSystemService(Context.ACTIVITY_SERVICE)).getAppTasks()) {
            ActivityManager.RecentTaskInfo i = t.getTaskInfo();
            if (isGame(i.baseActivity) || isGame(i.topActivity)) return t;
        }
        return null;
    }
    private static boolean isGame(ComponentName n) { return n != null && GameActivity.class.getName().equals(n.getClassName()); }

    // main returned by itself (Quit the game, or a refused start): SDL's thread asks for the end of the activity.
    @Override
    public void finish() {
        super.finish();
        if (Looper.myLooper() != Looper.getMainLooper()) endProcess();
    }

    // The activity goes first (swiped from the recent apps): SDL sends main its quit and waits for it here.
    @Override
    protected void onDestroy() {
        synchronized (messageboxSelection) { messageboxSelection.notifyAll(); }   // (main may be waiting on its message's OK)
        super.onDestroy();
        endProcess();
    }

    private static void endProcess() { Process.killProcess(Process.myPid()); }
}
