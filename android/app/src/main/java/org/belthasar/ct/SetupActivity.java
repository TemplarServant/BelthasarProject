package org.belthasar.ct;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.Intent;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Bundle;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.List;

// The first run: the game's data the player's computer made from their own dump (Belthasar for Windows or Linux, or
// tools/setup.py) is copied into the app's data folder through the system's file picker; the APK never carries any of
// it. Once ct_assets.dat is there the game starts at once on every launch. The files can also be copied by hand (adb
// push) -- docs/ANDROID.md.
// A new version may need the data made again: the screen then opens by itself, says so, and leaves the save and the options.
// One picker takes every file at once; each is known by its CONTENT, not its name (a cloud drive may rename it), and
// checked by the game's own code: a file that fails is dropped with the reason and the one already there stays.
public class SetupActivity extends Activity {
    static final String ASSETS = "ct_assets.dat";
    static final String WIDE = "ct_wide.dat";
    static final String SRAM = "ct_sram.srm";
    private static final int PICK_FILES = 1;
    private TextView status;
    private Button start;

    private File dataDir() {
        File d = getExternalFilesDir(null);
        if (d == null) d = getFilesDir();
        d.mkdirs();
        return d;
    }

    // The checks are the game's own (src/platform/player_files.c, in its library): the start (src/platform/android.c) asks the same function,
    // so this screen opens for every file the start would refuse, whatever a later version changes in them.
    static native String assetsProblem(String dir);              // null = the game runs on this folder's ct_assets.dat
    static native String wideProblem(String path);               // null = this version reads these Steam margins
    static native String fileName(String path, String[] why);    // what a picked file is kept as; null = why[0]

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
        if (!loadLibrary() || (problem() == null && !asked())) { startGame(); return; }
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
        if (request != PICK_FILES || result != RESULT_OK || data == null) return;
        List<Uri> uris = new ArrayList<>();
        ClipData clip = data.getClipData();
        if (clip != null) for (int k = 0; k < clip.getItemCount(); k++) uris.add(clip.getItemAt(k).getUri());
        else if (data.getData() != null) uris.add(data.getData());
        StringBuilder report = new StringBuilder();
        for (int k = 0; k < uris.size(); k++) {
            File tmp = new File(dataDir(), "picked-" + k + ".part");
            try {
                copy(uris.get(k), tmp);
                String[] why = { null };
                String name = fileName(tmp.getAbsolutePath(), why);
                if (name == null) {
                    tmp.delete();
                    report.append("Not kept: ").append(why[0]).append(".\n");
                    continue;
                }
                File to = new File(dataDir(), name);
                if (!tmp.renameTo(to)) throw new Exception("cannot write " + to);   // (over the old one, which stays if it fails)
                report.append("Kept as ").append(name).append(".\n");
            } catch (Exception e) {
                tmp.delete();
                report.append("Could not copy a file: ").append(e.getMessage()).append("\n");
            }
        }
        if (report.length() > 0) message(report.toString().trim());
        refresh();
    }

    private void copy(Uri from, File tmp) throws Exception {
        try (InputStream in = getContentResolver().openInputStream(from); OutputStream out = new FileOutputStream(tmp)) {
            if (in == null) throw new Exception("no stream");
            byte[] buf = new byte[1 << 16];
            for (int k; (k = in.read(buf)) > 0; ) out.write(buf, 0, k);
        }
    }

    private void message(String m) {
        new AlertDialog.Builder(this).setMessage(m).setPositiveButton(android.R.string.ok, null).show();
    }
}
