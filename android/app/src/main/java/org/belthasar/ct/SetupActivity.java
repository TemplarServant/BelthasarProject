package org.belthasar.ct;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.OpenableColumns;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

// The first run: the game's data the player's computer made from their own dump (Belthasar for Windows or Linux, or
// tools/setup.py) is copied into the app's data folder through the system's file picker; the APK never carries any of
// it. Once ct_assets.dat is there the game starts at once on every launch. The files can also be copied by hand (adb
// push) -- docs/ANDROID.md.
// A new version may need the data made again: the screen then opens by itself, says so, and leaves the save and the options.
// One picker takes every file at once; each is known by its CONTENT, not its name (a cloud drive may rename it), and
// checked by the game's own code: a file that fails is dropped with the reason and the one already there stays.
// A .zip is a pack (docs/ART_PACKS.md): the game's own code unpacks it into packs/.
public class SetupActivity extends Activity {
    static final String ASSETS = "ct_assets.dat";
    static final String WIDE = "ct_wide.dat";
    static final String SRAM = "ct_sram.srm";
    private static final int PICK_FILES = 1;
    private TextView status;
    private Button start;

    private File dataDir() { return dataDir(this); }
    private static File packsDir(Context c) { return new File(dataDir(c), "packs"); }   // (where the running game looks for them)
    private static File dataDir(Context c) {
        File d = c.getExternalFilesDir(null);
        if (d == null) d = c.getFilesDir();
        d.mkdirs();
        return d;
    }

    // The checks are the game's own (src/platform/player_files.c, in its library): the start (src/platform/android.c) asks the same function,
    // so this screen opens for every file the start would refuse, whatever a later version changes in them.
    static native String assetsProblem(String dir);              // null = the game runs on this folder's ct_assets.dat
    static native String wideProblem(String path);               // null = this version reads these Steam margins
    static native String fileName(String path, String[] why);    // what a picked file is kept as; null = why[0]
    static native boolean packIs(String path);                  // the file is a .zip
    // src/mods/packzip.c's CtPackInstall: out[0] the pack's name, out[1] what was done or why not. In UTF-8 bytes, as `said`, the
    // file's own name: JNI's strings are not UTF-8, and a stranger's name in one could be garbled or end the app.
    static native int packInstall(String path, byte[] said, String packs, byte[][] out);
    private static final int PACK_INSTALLED = 0, PACK_TAKEN = 2;   // (packzip.h)

    private static boolean loadLibrary() {
        try {
            for (String l : GameActivity.LIBRARIES) System.loadLibrary(l);
            return true;
        } catch (UnsatisfiedLinkError e) {
            return false;                                         // (SDL's activity shows its own message)
        }
    }

    private String problem() { return assetsProblem(dataDir().getAbsolutePath()); }

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        if (GameActivity.leaving(this)) { reopen(); return; }
        if (asked() && GameActivity.open(this) != null) { askToClose(); return; }
        if (!busy()) tidy(this);
        if (!loadLibrary() || (!busy() && (problem() == null && !asked()))) { startGame(); return; }
        buildUi();
    }

    protected boolean asked() { return false; }                  // the player asked for this screen (FilesActivity)

    // This screen again, once this process is gone.
    private void reopen() {
        startActivity(new Intent(this, ReopenActivity.class).putExtra(ReopenActivity.PID, android.os.Process.myPid())
                .putExtra(ReopenActivity.NEXT, getClass().getName()));
        finish();
    }

    // The game reads its files as it starts: it has to end before one is replaced.
    private void askToClose() {
        new AlertDialog.Builder(this)
                .setMessage("The game is open. To choose its files it has to close: what you did since your last save is lost.")
                .setPositiveButton("Close the game", (d, w) -> {
                    ActivityManager.AppTask game = GameActivity.open(this);
                    reopen();
                    if (game != null) game.finishAndRemoveTask();
                })
                .setNegativeButton("Back to the game", (d, w) -> startGame())
                .setOnCancelListener(d -> startGame())
                .show();
    }

    private void startGame() {
        startActivity(new Intent(this, GameActivity.class));
        finish();
    }

    private Button button(LinearLayout parent, String text, View.OnClickListener l) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setOnClickListener(l);
        parent.addView(b, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT,
                                                        LinearLayout.LayoutParams.WRAP_CONTENT));
        return b;
    }

    private void buildUi() {
        int pad = (int) (16 * getResources().getDisplayMetrics().density);
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(pad, pad, pad, pad);
        TextView title = new TextView(this);
        title.setText("Belthasar");
        title.setTextSize(22);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        col.addView(title);
        TextView info = new TextView(this);
        info.setText("This app does not include the game. Its data is made on a computer from your own dump of the US "
                + "ROM: Belthasar for Windows or Linux makes it when you choose the ROM on its first screen. Copy from "
                + "Belthasar's own folder (beside Belthasar.exe; up to 0.5.0, %APPDATA%\\BelthasarProject\\Belthasar\\ or "
                + "~/.local/share/BelthasarProject/Belthasar/) to this device:\n"
                + "  " + ASSETS + "  the game's data (needed)\n"
                + "  " + WIDE + "  the Steam release's widescreen margins (optional; made when Steam's copy is installed)\n"
                + "  " + SRAM + "  your battery save (optional)\n"
                + "  a pack of pictures, sounds or texts, as a .zip (optional; put on in the game's options)\n"
                + "then choose them below, all at once or one by one. Each file is checked before it is kept. They are "
                + "copied into:\n" + dataDir().getAbsolutePath() + "\n(you can also copy them there by hand with adb push).\n"
                + "A save and options already there stay: only a file you choose here replaces the one it is.");
        info.setPadding(0, pad / 2, 0, pad / 2);
        col.addView(info);
        status = new TextView(this);
        status.setTypeface(Typeface.MONOSPACE);
        status.setPadding(0, 0, 0, pad / 2);
        col.addView(status);
        button(col, "Choose the game's files", v -> pick());
        start = button(col, "Start the game", v -> startGame());
        ScrollView sv = new ScrollView(this);
        sv.addView(col);
        setContentView(sv);
        refresh();
    }

    private void refresh() {
        File d = dataDir();
        File assets = new File(d, ASSETS), wide = new File(d, WIDE), sram = new File(d, SRAM);
        String ap = problem(), wp = wide.isFile() ? wideProblem(wide.getAbsolutePath()) : null;
        status.setText("ct_assets:      " + (ap == null ? assets.length() + " bytes" : ap) + "\n"
                     + "Steam margins:  " + (!wide.isFile() ? "none (optional)" : wp == null ? wide.length() + " bytes" : wp) + "\n"
                     + "save:           " + (sram.isFile() ? sram.length() + " bytes" : "none"));
        start.setEnabled(ap == null);
    }

    private void pick() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        startActivityForResult(i, PICK_FILES);
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != PICK_FILES || result != RESULT_OK || data == null || busy()) return;
        List<Uri> uris = new ArrayList<>();
        ClipData clip = data.getClipData();
        if (clip != null) for (int k = 0; k < clip.getItemCount(); k++) uris.add(clip.getItemAt(k).getUri());
        else if (data.getData() != null) uris.add(data.getData());
        work(getApplicationContext(), c -> {
            StringBuilder said = new StringBuilder();
            for (int k = 0; k < uris.size(); k++) said.append(keep(c, uris.get(k), new File(dataDir(c), PICKED + k + PART)));
            return said.toString();
        });
    }

    // ---- The work: copying, checking and unpacking, off the screen's thread. It is the process's, not this screen's, which
    // may be closed and opened again meanwhile: whichever is open shows how it stands (show), and what came of it.
    private interface Job { String run(Context c); }
    private static class Taken {                                  // a pack whose name another has: the player is asked
        final File zip; final byte[] said; final String name;
        Taken(File zip, byte[] said, String name) { this.zip = zip; this.said = said; this.name = name; }
    }
    private static final String PICKED = "picked-", PART = ".part", NEW = ".new-", OLD = ".old-";   // (.new-: packzip.c's own)
    private static final long LONGEST = 2L << 30;                 // no file the game takes is as long
    private static final ExecutorService WORKER = Executors.newSingleThreadExecutor();   // (one at a time, in order)
    private static final List<SetupActivity> shown = new ArrayList<>();   // these four: the screen's thread only
    private static final List<Taken> taken = new ArrayList<>();
    private static boolean working;
    private static String report;
    private AlertDialog dialog;

    private static boolean busy() { return working || report != null || !taken.isEmpty(); }

    private static void work(Context c, Job job) {
        working = true;
        showAll();
        WORKER.execute(() -> {
            String said;
            try { said = job.run(c).trim(); } catch (Throwable e) { said = "It stopped: " + e; }
            final String s = said;
            new Handler(Looper.getMainLooper()).post(() -> {
                working = false;
                if (!s.isEmpty()) report = s;
                showAll();
            });
        });
    }

    private static void showAll() { for (SetupActivity a : new ArrayList<>(shown)) a.show(); }

    @Override
    protected void onStart() {
        super.onStart();
        if (status == null) return;                               // (on its way to the game: nothing is built)
        shown.add(this);
        show();
    }

    @Override
    protected void onStop() {
        shown.remove(this);
        if (dialog != null) dialog.dismiss();
        dialog = null;
        super.onStop();
    }

    // What is to be said now: that it works, what came of it, then a question for each pack that is there already.
    private void show() {
        if (dialog != null) dialog.dismiss();
        dialog = null;
        refresh();
        AlertDialog.Builder b = new AlertDialog.Builder(this).setCancelable(false);
        if (working) b.setMessage("Copying and checking...\nA large pack takes a while.");
        else if (report != null) b.setMessage(report).setPositiveButton(android.R.string.ok, (d, w) -> { report = null; showAll(); });
        else if (!taken.isEmpty()) {
            final Taken t = taken.get(0);
            b.setMessage("There is a pack named " + t.name + " already. Replace it with the one you chose?")
                    .setPositiveButton("Replace", (d, w) -> { taken.remove(t); work(getApplicationContext(), c -> replace(c, t)); })
                    .setNegativeButton("Cancel", (d, w) -> { taken.remove(t); t.zip.delete(); showAll(); });
        } else return;
        dialog = b.create();
        if (working) dialog.getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        dialog.show();
    }

    // One picked file, copied and put where it goes. Returns the line that says so.
    private static String keep(Context c, Uri from, File tmp) {
        boolean asked = false;
        try {
            copy(c, from, tmp);
            if (packIs(tmp.getAbsolutePath())) {                  // (first: fileName takes any file of a save's length for one)
                byte[] said = nameOf(c, from).getBytes(StandardCharsets.UTF_8);
                byte[][] out = new byte[2][];
                int r = packInstall(tmp.getAbsolutePath(), said, packsDir(c).getAbsolutePath(), out);
                if (r == PACK_TAKEN) {
                    asked = true;
                    final Taken t = new Taken(tmp, said, text(out[0]));
                    new Handler(Looper.getMainLooper()).post(() -> taken.add(t));
                    return "";
                }
                return r == PACK_INSTALLED ? installed(out) : "Pack not installed: " + text(out[1]) + ".\n";
            }
            String[] why = { null };
            String name = fileName(tmp.getAbsolutePath(), why);
            if (name == null) return "Not kept: " + why[0] + ".\n";
            File to = new File(dataDir(c), name);
            if (!tmp.renameTo(to)) throw new Exception("cannot write " + to);   // (over the old one, which stays if it fails)
            return "Kept as " + name + ".\n";
        } catch (Exception e) {
            return "Could not copy a file: " + e.getMessage() + "\n";
        } finally {
            if (!asked) tmp.delete();
        }
    }

    // The old pack is moved aside, and comes back if the new one is not installed.
    private static String replace(Context c, Taken t) {
        File packs = packsDir(c), now = new File(packs, t.name), old = new File(packs, OLD + t.name);
        try {
            if (!now.renameTo(old)) return "Pack not replaced: the one that is there cannot be moved.";
            byte[][] out = new byte[2][];
            int r = packInstall(t.zip.getAbsolutePath(), t.said, packs.getAbsolutePath(), out);
            if (r == PACK_INSTALLED) { remove(old); return installed(out); }
            return "Pack not replaced: " + text(out[1]) + ". " + (old.renameTo(now) ? "The one that was there stays."
                    : "The one that was there comes back when this screen is opened again.");
        } finally {
            t.zip.delete();
        }
    }

    private static String installed(byte[][] out) {
        return "Pack installed: " + text(out[0]) + " (" + text(out[1]) + "). To use it, choose it in the game: the options, Video, Pack.\n";
    }

    // What a stopped copy or installation left: a pack that was moved aside comes back, the rest goes.
    private static void tidy(Context c) {
        final List<File> gone = new ArrayList<>();
        File[] in = packsDir(c).listFiles(), data = dataDir(c).listFiles();
        if (in != null) for (File f : in) {
            String n = f.getName();
            if (n.startsWith(OLD) && !new File(packsDir(c), n.substring(OLD.length())).exists()
                    && f.renameTo(new File(packsDir(c), n.substring(OLD.length())))) continue;
            if (n.startsWith(OLD) && new File(packsDir(c), n.substring(OLD.length())).exists() || n.startsWith(NEW)) gone.add(f);
        }
        if (data != null) for (File f : data) if (f.getName().startsWith(PICKED) && f.getName().endsWith(PART)) gone.add(f);
        if (!gone.isEmpty()) WORKER.execute(() -> { for (File f : gone) remove(f); });
    }

    private static void remove(File f) {
        if (f.delete()) return;                                   // (a file, an empty folder, a link: a link is not followed)
        File[] in = f.listFiles();
        if (in != null) for (File g : in) remove(g);
        f.delete();
    }

    private static String text(byte[] utf8) { return utf8 == null ? "" : new String(utf8, StandardCharsets.UTF_8); }

    private static String nameOf(Context c, Uri from) {           // the file's name where it was picked
        try (Cursor q = c.getContentResolver().query(from, new String[] { OpenableColumns.DISPLAY_NAME }, null, null, null)) {
            if (q != null && q.moveToFirst() && q.getString(0) != null) return q.getString(0);
        } catch (RuntimeException e) {                            // (another app's provider: it may fail as it likes)
        }
        return "pack.zip";
    }

    private static void copy(Context c, Uri from, File tmp) throws Exception {
        try (InputStream in = c.getContentResolver().openInputStream(from); OutputStream out = new FileOutputStream(tmp)) {
            if (in == null) throw new Exception("no stream");
            byte[] buf = new byte[1 << 16];
            long all = 0;
            for (int k; (k = in.read(buf)) > 0; out.write(buf, 0, k))
                if ((all += k) >= LONGEST) throw new Exception("it has 2 GB or more");
        }
    }
}
