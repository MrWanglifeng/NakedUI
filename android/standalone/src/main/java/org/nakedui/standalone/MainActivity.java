package org.nakedui.standalone;

import org.nakedui.NakedUIActivity;

public final class MainActivity extends NakedUIActivity {
    @Override protected String nativeLibrary() { return "nakedui_demo"; }
    @Override protected String pageId() { return "standalone"; }
}
