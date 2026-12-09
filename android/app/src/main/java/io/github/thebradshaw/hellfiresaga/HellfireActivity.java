package io.github.thebradshaw.hellfiresaga;

import android.content.Intent;
import android.net.Uri;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

import org.libsdl.app.SDLActivity;

/**
 * The game is all C (libmain.so); this only adds the ROM file picker, which
 * Android offers to Java alone. The chosen file is copied into the app's own
 * folder and handed to the game as an SDL drop event, like a file dropped on
 * the PC window. The game checks it (src/launcher.c) and keeps it if it's the
 * patched HellFire Saga ROM.
 */
public class HellfireActivity extends SDLActivity {
    private static final int PICK_ROM = 4242;
    private static final long MAX_ROM_BYTES = 16L << 20;

    /** Command-line arguments for the game, e.g. for a test run:
        am start -n io.github.thebradshaw.hellfiresaga/.HellfireActivity --es hellfire_args --native-selftest */
    @Override
    protected String[] getArguments() {
        String args = getIntent() != null ? getIntent().getStringExtra("hellfire_args") : null;
        return args != null && !args.isEmpty() ? args.split(" ") : new String[0];
    }

    /** Called from C (src/android.c). */
    public void pickRom() {
        runOnUiThread(new Runnable() {
            @Override public void run() {
                Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                pick.addCategory(Intent.CATEGORY_OPENABLE);
                pick.setType("*/*");
                try {
                    startActivityForResult(pick, PICK_ROM);
                } catch (Exception e) {
                    Intent get = new Intent(Intent.ACTION_GET_CONTENT);
                    get.addCategory(Intent.CATEGORY_OPENABLE);
                    get.setType("*/*");
                    try { startActivityForResult(get, PICK_ROM); } catch (Exception ignored) { }
                }
            }
        });
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != PICK_ROM || resultCode != RESULT_OK || data == null || data.getData() == null)
            return;
        final Uri uri = data.getData();
        new Thread(new Runnable() {
            @Override public void run() {
                File out = new File(getFilesDir(), "picked.gen");
                InputStream in = null;
                OutputStream os = null;
                try {
                    in = getContentResolver().openInputStream(uri);
                    os = new FileOutputStream(out);
                    byte[] buf = new byte[1 << 16];
                    long total = 0;
                    int n;
                    while ((n = in.read(buf)) > 0 && total < MAX_ROM_BYTES) {
                        os.write(buf, 0, n);
                        total += n;
                    }
                } catch (Exception e) {
                    out.delete();
                } finally {
                    try { if (in != null) in.close(); } catch (Exception ignored) { }
                    try { if (os != null) os.close(); } catch (Exception ignored) { }
                }
                // The game reports what it found, including a failed copy.
                SDLActivity.onNativeDropFile(out.getAbsolutePath());
            }
        }).start();
    }
}
