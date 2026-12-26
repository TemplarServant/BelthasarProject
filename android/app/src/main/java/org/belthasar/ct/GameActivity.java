package org.belthasar.ct;

import org.libsdl.app.SDLActivity;

// SDL's activity, running libmain.so's SDL_main (src/field.c's main). Its data folder is getExternalFilesDir(null),
// where SetupActivity put the player's files (src/android.c reads the same folder).
public class GameActivity extends SDLActivity {
    static final String[] LIBRARIES = { "SDL2", "main" };    // (SetupActivity loads them too, for the files' checks)

    @Override
    protected String[] getLibraries() {
        return LIBRARIES;
    }
}
