package org.gothic3.android;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Outline;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.graphics.drawable.RippleDrawable;
import android.text.TextUtils;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.view.Gravity;
import android.view.View;
import android.view.ViewOutlineProvider;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.PopupMenu;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/**
 * Launcher in the style of OpenGothic-Android: a card of the game with its state and one main button
 * (access to the files, choice of the folder, play) and a menu. The chosen folder is written to
 * g3path.txt in the folder of the application (getExternalFilesDir), which the engine reads at the start.
 */
public final class LauncherActivity extends Activity {
    private static final int REQUEST_STORAGE = 1;
    private static final int CREAM = 0xfff1e6cf;
    private static final int GREY  = 0xffb9b2a6;
    private static final int GOLD  = 0xffd4a64a;
    private static final int GREEN = 0xff8fbf6a;
    private static final File LOG   = new File("/storage/emulated/0/Download/Gothic3-log.txt");
    private static final File CRASH = new File("/storage/emulated/0/Download/Gothic3-crash.txt");

    private TextView    state, where, saves;
    private Button      primary;
    private ProgressBar busy;
    private View        card;
    private boolean     starting;

    @Override
    public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if(focus)
            GameActivity.hideBars(getWindow());   // back from a dialog or the settings: full screen again
    }

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        // (Fix 1756) an APK opened by "Open" of the installer: the icon of the phone then puts a second launcher over the running game
        // instead of showing it (Android compares the intents) - this one goes away and the game is seen again
        if(!isTaskRoot() && Intent.ACTION_MAIN.equals(getIntent().getAction()) && getIntent().hasCategory(Intent.CATEGORY_LAUNCHER)) {
            finish();
            return;
        }
        GameActivity.fullScreen(getWindow());
        installCrashLog();

        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.HORIZONTAL);
        page.setGravity(Gravity.CENTER);
        page.setPadding(dp(32), dp(16), dp(32), dp(16));
        // dark, with a warm glow behind the card (as the light of a fire)
        GradientDrawable base = new GradientDrawable(GradientDrawable.Orientation.TL_BR, new int[] {0xff17120d, 0xff060504});
        GradientDrawable glow = new GradientDrawable();
        glow.setGradientType(GradientDrawable.RADIAL_GRADIENT);
        glow.setColors(new int[] {0x40d4a64a, 0x00d4a64a});
        glow.setGradientCenter(0.75f, 0.5f);
        glow.setGradientRadius(dp(420));
        page.setBackground(new LayerDrawable(new android.graphics.drawable.Drawable[] {base, glow}));

        // left: the header
        LinearLayout header = new LinearLayout(this);
        header.setOrientation(LinearLayout.VERTICAL);
        header.setGravity(Gravity.CENTER_VERTICAL);
        // (Fix 1584) the name of the port; "Gothic 3" stays only where it names the game (the card on the right)
        TextView name = text("G3 Android", 40, CREAM);
        name.setTypeface(Typeface.create("serif", Typeface.BOLD));
        name.setShadowLayer(dp(8), 0, dp(2), 0xaa000000);
        header.addView(name);
        View line = new View(this);
        line.setBackground(new GradientDrawable(GradientDrawable.Orientation.LEFT_RIGHT, new int[] {GOLD, 0x00d4a64a}));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(dp(180), dp(2));
        lp.setMargins(0, dp(6), 0, dp(10));
        header.addView(line, lp);
        TextView ver = text("Port fanowski · wersja " + version(), 14, GREY);
        ver.setLetterSpacing(0.05f);
        header.addView(ver);
        TextView note = text("Wymaga własnej kopii Gothic 3 (Steam, GOG).\nGothic 3 © THQ Nordic GmbH, twórca: Piranha Bytes.\n"
                + "Projekt fanowski, niezwiązany z THQ Nordic ani Piranha Bytes.", 12, 0xff8a8378);
        note.setPadding(0, dp(18), 0, 0);
        note.setLineSpacing(dp(2), 1f);
        header.addView(note);
        page.addView(header, new LinearLayout.LayoutParams(0, -2, 1));

        // right: the card of the game
        card = buildCard();
        int h = Math.min(dp(340), getResources().getDisplayMetrics().heightPixels - dp(40));
        page.addView(card, new LinearLayout.LayoutParams(dp(310), h));
        setContentView(page);

        // the card comes in gently
        card.setAlpha(0f);
        card.setTranslationY(dp(16));
        card.animate().alpha(1f).translationY(0).setDuration(320).setStartDelay(80).start();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (isFinishing())
            return;             // (Fix 1756)
        starting = false;       // back from the game: the button again
        refresh();
    }

    // ---------------------------------------------------------------- card

    private View buildCard() {
        final int radius = dp(22);
        FrameLayout card = new FrameLayout(this);
        card.setClipToOutline(true);
        card.setOutlineProvider(new ViewOutlineProvider() {
            @Override
            public void getOutline(View view, Outline outline) {
                outline.setRoundRect(0, 0, view.getWidth(), view.getHeight(), radius);
            }
        });
        card.setElevation(dp(14));
        card.setBackground(new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
                new int[] {0xff5e4930, 0xff2c2119, 0xff0d0a08}));
        // a thin golden edge over it all
        GradientDrawable edge = new GradientDrawable();
        edge.setColor(0x00000000);
        edge.setCornerRadius(radius);
        edge.setStroke(dp(1), 0x66d4a64a);
        card.setForeground(edge);

        // an own cover can be put as cover.png / cover.jpg / cover.webp into the folder of the application
        Bitmap cover = loadCover();
        if (cover != null) {
            ImageView img = new ImageView(this);
            img.setScaleType(ImageView.ScaleType.CENTER_CROP);
            img.setImageBitmap(cover);
            card.addView(img, new FrameLayout.LayoutParams(-1, -1));
        } else {
            TextView mark = text("III", 132, 0x2ef1e6cf);
            mark.setTypeface(Typeface.create("serif", Typeface.BOLD));
            mark.setGravity(Gravity.CENTER_HORIZONTAL);
            mark.setPadding(0, dp(8), 0, 0);
            card.addView(mark, new FrameLayout.LayoutParams(-1, -2, Gravity.TOP));
        }

        View shade = new View(this);
        shade.setBackground(new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
                new int[] {0x00000000, 0x55070605, 0xf5070605}));
        card.addView(shade, new FrameLayout.LayoutParams(-1, -1));

        LinearLayout info = new LinearLayout(this);
        info.setOrientation(LinearLayout.VERTICAL);
        info.setPadding(dp(16), dp(10), dp(16), dp(16));
        card.addView(info, new FrameLayout.LayoutParams(-1, -2, Gravity.BOTTOM));

        TextView title = text("Gothic 3", 26, CREAM);
        title.setTypeface(Typeface.create("serif", Typeface.NORMAL));
        info.addView(title);
        info.addView(text("Myrtana · port na Androida", 13, GREY));

        // the state: a coloured dot and one line, under it the folder and the saves, small
        state = text("", 13, CREAM);
        state.setPadding(0, dp(10), 0, 0);
        state.setMaxLines(3);
        info.addView(state);
        where = text("", 11, 0xff8a8378);
        where.setSingleLine(true);
        where.setEllipsize(TextUtils.TruncateAt.MIDDLE);
        info.addView(where);
        saves = text("", 11, 0xff8a8378);
        saves.setPadding(0, 0, 0, dp(10));
        info.addView(saves);

        // the main button: gold, a ripple under the finger, a spinner while the game starts
        FrameLayout btn = new FrameLayout(this);
        primary = new Button(this);
        primary.setAllCaps(false);
        primary.setTextSize(17);
        primary.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        primary.setTextColor(0xff1a1208);
        primary.setStateListAnimator(null);
        GradientDrawable gold = new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM, new int[] {0xffe6c06a, 0xffc0903a});
        gold.setCornerRadius(dp(12));
        primary.setBackground(new RippleDrawable(ColorStateList.valueOf(0x55ffffff), gold, null));
        primary.setOnClickListener(v -> onPrimary());
        btn.addView(primary, new FrameLayout.LayoutParams(-1, -1));
        busy = new ProgressBar(this);
        busy.setIndeterminateTintList(ColorStateList.valueOf(0xff1a1208));
        busy.setVisibility(View.GONE);
        busy.setElevation(dp(4));
        FrameLayout.LayoutParams bp = new FrameLayout.LayoutParams(dp(24), dp(24), Gravity.CENTER_VERTICAL | Gravity.START);
        bp.setMargins(dp(14), 0, 0, 0);
        btn.addView(busy, bp);
        info.addView(btn, new LinearLayout.LayoutParams(-1, dp(48)));

        TextView menu = text("⋮", 22, CREAM);
        menu.setGravity(Gravity.CENTER);
        menu.setBackground(new RippleDrawable(ColorStateList.valueOf(0x44ffffff), round(0x77070605, dp(18)), null));
        menu.setOnClickListener(this::showMenu);
        FrameLayout.LayoutParams mp = new FrameLayout.LayoutParams(dp(36), dp(36), Gravity.TOP | Gravity.END);
        mp.setMargins(0, dp(10), dp(10), 0);
        card.addView(menu, mp);
        return card;
    }

    private void onPrimary() {
        if (starting) return;
        if (!hasAccess()) { requestAccess(); return; }
        if (currentData() == null) { showPicker(startFolder()); return; }
        // the answer at once: the engine starts in a process of its own and reads the archives a few seconds before
        // its first picture, the button showed nothing meanwhile (as if the touch was lost)
        starting = true;
        primary.setText("Wczytywanie…");
        primary.setEnabled(false);
        busy.setVisibility(View.VISIBLE);
        state.setText(TextUtils.concat(dot(GOLD), "  Uruchamianie silnika…"));
        primary.postDelayed(() -> {
            startActivity(new Intent(this, GameActivity.class));
            overridePendingTransition(android.R.anim.fade_in, android.R.anim.fade_out);
        }, 60);   // one frame for the button to show it
    }

    private void showMenu(View anchor) {
        PopupMenu m = new PopupMenu(this, anchor);
        m.getMenu().add(0, 1, 0, "Zmień folder z danymi");
        m.getMenu().add(0, 2, 1, "Pokaż log");
        m.getMenu().add(0, 3, 2, "Pokaż raport awarii");
        m.getMenu().add(0, 4, 3, "Dostęp do plików");
        m.setOnMenuItemClickListener(item -> {
            switch (item.getItemId()) {
                case 1: if (hasAccess()) showPicker(startFolder()); else requestAccess(); return true;
                case 2: showText("Log", logFile()); return true;
                case 3: showText("Raport awarii", CRASH); return true;
                case 4: requestAccess(); return true;
            }
            return false;
        });
        m.show();
    }

    private void refresh() {
        boolean ok   = hasAccess();
        String  path = savedPath();
        File    data = currentData();
        primary.setEnabled(true);
        busy.setVisibility(View.GONE);
        where.setText("");
        saves.setText("");
        if (!ok) {
            state.setText(TextUtils.concat(dot(GOLD), "  Potrzebny dostęp do plików, żeby czytać dane gry."));
            primary.setText("Zezwól na dostęp do plików");
        } else if (data == null) {
            state.setText(TextUtils.concat(dot(GOLD), (path.isEmpty() ? "  Wskaż folder Gothic 3 albo jego folder Data."
                                                       : "  Brak plików gry (_compiledMesh.pak) w folderze:")));
            where.setText(path);
            primary.setText("Wybierz folder z danymi");
        } else {
            state.setText(TextUtils.concat(dot(GREEN), "  Gotowe do gry"));
            where.setText(data.getAbsolutePath());
            int n = saveCount(data);
            saves.setText(n == 0 ? "Brak zapisanych gier" : "Zapisane gry: " + n);
            primary.setText("Graj");
        }
    }

    /** A coloured dot in front of the state (the text itself stays cream) */
    private CharSequence dot(int color) {
        android.text.SpannableString s = new android.text.SpannableString("●");
        s.setSpan(new android.text.style.ForegroundColorSpan(color), 0, 1, 0);
        return s;
    }

    /** The saved games, in Gothic3Android/saves next to Data */
    private static int saveCount(File data) {
        File dir = data.getParentFile() == null ? null : new File(new File(data.getParentFile(), "Gothic3Android"), "saves");
        String[] names = dir == null ? null : dir.list();
        if (names == null) return 0;
        int n = 0;
        for (String s : names)
            if (s.toLowerCase().endsWith(".sav")) ++n;
        return n;
    }

    // ---------------------------------------------------------------- access to the files

    private boolean hasAccess() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R)
            return Environment.isExternalStorageManager();
        return checkSelfPermission(android.Manifest.permission.READ_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED;
    }

    private void requestAccess() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            try {
                Intent i = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION);
                i.setData(Uri.parse("package:" + getPackageName()));
                startActivity(i);
            } catch (Exception e) {
                startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
            }
        } else {
            requestPermissions(new String[] {android.Manifest.permission.READ_EXTERNAL_STORAGE,
                    android.Manifest.permission.WRITE_EXTERNAL_STORAGE}, REQUEST_STORAGE);
        }
    }

    @Override
    public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(request, permissions, results);
        refresh();
    }

    // ---------------------------------------------------------------- the folder of the game

    private File appFolder() {
        File dir = getExternalFilesDir(null);
        if (dir == null)
            dir = getFilesDir();
        dir.mkdirs();
        return dir;
    }

    /** The log: in the folder of the game (Gothic3Android next to Data) when the engine could write there, else Download. */
    private File logFile() {
        File data = currentData();
        if (data != null && data.getParentFile() != null) {
            File f = new File(new File(data.getParentFile(), "Gothic3Android"), "Gothic3-log.txt");
            if (f.exists())
                return f;
        }
        return LOG;
    }

    private File configFile() {
        return new File(appFolder(), "g3path.txt");
    }

    private String savedPath() {
        File f = configFile();
        if (!f.exists())
            return "";
        try (FileInputStream in = new FileInputStream(f)) {
            byte[] b = new byte[4096];
            int n = in.read(b);
            return n > 0 ? new String(b, 0, n, StandardCharsets.UTF_8).trim() : "";
        } catch (Exception e) {
            return "";
        }
    }

    private void savePath(String path) {
        try (FileOutputStream out = new FileOutputStream(configFile())) {
            out.write((path + "\n").getBytes(StandardCharsets.UTF_8));
        } catch (Exception e) {
            message("Nie udało się zapisać wyboru: " + e.getMessage());
        }
    }

    private File currentData() {
        String p = savedPath();
        return p.isEmpty() ? null : dataFolder(new File(p));
    }

    private File startFolder() {
        String p = savedPath();
        File f = p.isEmpty() ? null : new File(p);
        if (f != null && f.isDirectory() && f.canRead())
            return f;
        return Environment.getExternalStorageDirectory();
    }

    /** The folder with the archives: the given one or its Data subfolder, null when neither has them. */
    private static File dataFolder(File dir) {
        if (dir == null)
            return null;
        if (hasArchives(dir))
            return dir;
        File data = new File(dir, "Data");
        return hasArchives(data) ? data : null;
    }

    private static boolean hasArchives(File dir) {
        String[] names = dir.list();
        if (names == null)
            return false;
        for (String n : names)
            if (n.equalsIgnoreCase("_compiledMesh.pak"))
                return true;
        return false;
    }

    private void showPicker(final File dir) {
        final List<File>   dirs  = new ArrayList<>();
        final List<String> names = new ArrayList<>();
        File parent = dir.getParentFile();
        if (parent != null && parent.canRead()) {
            dirs.add(parent);
            names.add("⬆  ..");
        }
        File[] list = dir.listFiles();
        if (list != null) {
            Arrays.sort(list, (a, b) -> a.getName().compareToIgnoreCase(b.getName()));
            for (File f : list) {
                if (!f.isDirectory() || f.getName().startsWith("."))
                    continue;
                dirs.add(f);
                names.add((dataFolder(f) != null ? "★  " : "📁  ") + f.getName());
            }
        }
        ListView view = new ListView(this);
        view.setAdapter(new ArrayAdapter<>(this, android.R.layout.simple_list_item_1, names));
        final File found = dataFolder(dir);
        AlertDialog.Builder b = new AlertDialog.Builder(this)
                .setTitle(dir.getAbsolutePath())
                .setView(view)
                .setNegativeButton("Anuluj", null);
        if (found != null)
            b.setPositiveButton("Wybierz ten folder", (d, w) -> { savePath(found.getAbsolutePath()); refresh(); });
        final AlertDialog dlg = b.create();
        view.setOnItemClickListener((a, v, pos, id) -> {
            dlg.dismiss();
            showPicker(dirs.get(pos));
        });
        dlg.show();
    }

    // ---------------------------------------------------------------- logs

    private void installCrashLog() {
        final Thread.UncaughtExceptionHandler prev = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((t, e) -> {
            try (FileOutputStream out = new FileOutputStream(CRASH)) {
                StringWriter sw = new StringWriter();
                e.printStackTrace(new PrintWriter(sw));
                out.write(("Launcher: " + sw).getBytes(StandardCharsets.UTF_8));
            } catch (Exception ignored) {
            }
            if (prev != null)
                prev.uncaughtException(t, e);
        });
    }

    private void showText(String title, File f) {
        String s;
        if (!f.exists()) {
            s = "Brak pliku " + f.getAbsolutePath();
        } else {
            try (FileInputStream in = new FileInputStream(f)) {
                byte[] b = new byte[(int) Math.min(f.length(), 64 * 1024)];
                int n = in.read(b);
                s = new String(b, 0, Math.max(n, 0), StandardCharsets.UTF_8);
            } catch (Exception e) {
                s = "Nie można odczytać: " + e.getMessage();
            }
        }
        TextView t = text(s, 12, 0xffe8e2d6);
        t.setTextIsSelectable(true);
        t.setPadding(dp(16), dp(8), dp(16), dp(8));
        ScrollView sv = new ScrollView(this);
        sv.addView(t);
        new AlertDialog.Builder(this).setTitle(title).setView(sv).setPositiveButton("OK", null).show();
    }

    // ---------------------------------------------------------------- helpers

    private Bitmap loadCover() {
        for (String n : new String[] {"cover.png", "cover.jpg", "cover.webp"}) {
            File f = new File(appFolder(), n);
            if (f.exists()) {
                Bitmap b = BitmapFactory.decodeFile(f.getAbsolutePath());
                if (b != null)
                    return b;
            }
        }
        return null;
    }

    private String version() {
        try {
            return getPackageManager().getPackageInfo(getPackageName(), 0).versionName;
        } catch (Exception e) {
            return "?";
        }
    }

    private void message(String s) {
        new AlertDialog.Builder(this).setMessage(s).setPositiveButton("OK", null).show();
    }

    private TextView text(String s, int size, int color) {
        TextView v = new TextView(this);
        v.setText(s);
        v.setTextSize(size);
        v.setTextColor(color);
        return v;
    }

    private GradientDrawable round(int fill, int radius) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(fill);
        d.setCornerRadius(radius);
        return d;
    }

    private int dp(int v) {
        return Math.round(v * getResources().getDisplayMetrics().density);
    }
}
