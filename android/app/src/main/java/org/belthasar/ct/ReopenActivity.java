package org.belthasar.ct;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.Process;
import android.os.SystemClock;
import android.system.ErrnoException;
import android.system.Os;

// Nothing on screen, in a process of its own: it waits for the one the last game is leaving (GameActivity.leaving) to end,
// then opens the app again in a clean one.
public class ReopenActivity extends Activity {
    static final String PID = "pid", NEXT = "next";               // the process to wait for, the screen to open
    private static final long LONGEST_MS = 3000;                  // (Android ends a removed app itself after one second)

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        final int pid = getIntent().getIntExtra(PID, 0);
        final long end = SystemClock.uptimeMillis() + LONGEST_MS;
        final Handler h = new Handler(Looper.getMainLooper());
        h.post(new Runnable() {
            @Override
            public void run() {
                if (running(pid)) {
                    if (SystemClock.uptimeMillis() >= end) Process.killProcess(pid);
                    h.postDelayed(this, 30);
                    return;
                }
                startActivity(new Intent().setClassName(ReopenActivity.this, getIntent().getStringExtra(NEXT)));
                finish();
            }
        });
    }

    // (signal 0 asks and sends nothing; Android hides /proc/<pid>, the app's own too)
    private static boolean running(int pid) {
        if (pid <= 0) return false;
        try { Os.kill(pid, 0); return true; } catch (ErrnoException e) { return false; }
    }
}
