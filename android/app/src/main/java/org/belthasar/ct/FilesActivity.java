package org.belthasar.ct;

// The file screen asked for by the player (the icon's shortcut, res/xml/shortcuts.xml): it opens with the game's data in
// place too, to put in other data, the Steam margins or a save.
public class FilesActivity extends SetupActivity {
    @Override
    protected boolean asked() { return true; }
}
