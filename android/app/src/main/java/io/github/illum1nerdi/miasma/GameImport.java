package io.github.illum1nerdi.miasma;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.ContentResolver;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.provider.OpenableColumns;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.nio.channels.FileChannel;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

// The player's own copy of the game, chosen in Android's file picker from the launcher's Game files page (launcher.cpp)
// and copied into the app's assets folder: a disc image (.iso), or the folder of an extracted disc (default.xbe with
// its data, movie and sound folders; the folder above it does too, and one with a disc image in it). Nothing of the
// player's is changed. A file takes its name once it is whole, and default.xbe, which the launcher looks for, is last:
// a copy that was stopped never passes for a game. The same folder chosen again goes on where it was stopped.
final class GameImport {
    static final int REQUEST = 0x4D47;  // above SDL's own requests, which count from 0

    // what the launcher is told (launcher.cpp has the same numbers)
    private static final int COPYING = 1, DONE = 2, CANCELLED = 3, NO_SPACE = 4, NOT_DISC = 5, NO_GAME = 6, FAILED = 7;

    private static native void report(int state, float progress, String text);

    private static File assets;
    private static boolean folder;
    private static volatile boolean cancel;

    private static final class Stopped extends Exception {
        final int state;
        Stopped(int state) { this.state = state; }
    }

    private static final class Item {
        Uri uri;
        String name;
        boolean dir;
        long size;
        String path;  // under assets
    }

    private final ContentResolver resolver;
    private long total, done;

    private GameImport(ContentResolver resolver) {
        this.resolver = resolver;
    }

    // from the launcher's thread: the picker, for a folder or a disc image
    static void pick(Activity activity, boolean pickFolder, String to) {
        activity.runOnUiThread(() -> {
            folder = pickFolder;
            assets = new File(to);
            Intent intent = new Intent(pickFolder ? Intent.ACTION_OPEN_DOCUMENT_TREE : Intent.ACTION_OPEN_DOCUMENT);
            if (!pickFolder) {
                intent.addCategory(Intent.CATEGORY_OPENABLE);
                intent.setType("*/*");  // few devices know an .iso's type
            }
            try {
                activity.startActivityForResult(intent, REQUEST);
            } catch (ActivityNotFoundException e) {
                report(FAILED, 0, "no file picker");
            }
        });
    }

    static void stop() {
        cancel = true;
    }

    static void picked(Activity activity, int result, Intent data) {
        Uri uri = result == Activity.RESULT_OK && data != null ? data.getData() : null;
        if (uri == null || assets == null) {
            report(CANCELLED, 0, "");
            return;
        }
        cancel = false;
        report(COPYING, 0, "");
        final boolean tree = folder;
        final File to = assets;
        final ContentResolver resolver = activity.getApplicationContext().getContentResolver();
        new Thread(() -> {
            try {
                GameImport copy = new GameImport(resolver);
                report(DONE, 1, tree ? copy.tree(uri, to) : copy.image(uri, to));
            } catch (Stopped e) {
                report(e.state, 0, "");
            } catch (Exception e) {
                String why = e.getMessage();
                report(FAILED, 0, why == null ? e.getClass().getSimpleName() : why);
            }
        }, "game import").start();
    }

    private String image(Uri uri, File to) throws IOException, Stopped {
        Item item = new Item();
        item.uri = uri;
        item.name = "game.iso";
        try (Cursor c = resolver.query(uri, new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE}, null, null, null)) {
            if (c != null && c.moveToFirst()) {
                if (!c.isNull(0)) item.name = c.getString(0);
                if (!c.isNull(1)) item.size = c.getLong(1);
            }
        }
        return image(item, to);
    }

    private String image(Item item, File to) throws IOException, Stopped {
        if (!isDisc(item.uri)) throw new Stopped(NOT_DISC);
        String name = safe(item.name);
        if (!name.toLowerCase(Locale.ROOT).endsWith(".iso")) name += ".iso";  // what the game looks for
        File file = new File(to, name);
        makeFolder(to);
        total = item.size;
        if (total > 0 && total > to.getUsableSpace()) throw new Stopped(NO_SPACE);
        copy(item, file);
        return name;
    }

    // an Xbox disc's file system, by its name at the start of the game's partition (the SDK's disc.cpp)
    private boolean isDisc(Uri uri) throws IOException {
        byte[] magic = "MICROSOFT*XBOX*MEDIA".getBytes(StandardCharsets.US_ASCII);
        try (ParcelFileDescriptor fd = resolver.openFileDescriptor(uri, "r")) {
            if (fd == null) throw new IOException("not readable");
            FileChannel in = new FileInputStream(fd.getFileDescriptor()).getChannel();
            for (long partition : new long[] {0, 0x18300000L, 0xFD90000L}) {
                ByteBuffer found = ByteBuffer.allocate(magic.length);
                long at = partition + 0x10000;
                while (found.hasRemaining()) {
                    int n = in.read(found, at + found.position());
                    if (n <= 0) break;
                }
                if (java.util.Arrays.equals(found.array(), magic)) return true;
            }
        }
        return false;
    }

    private String tree(Uri tree, File to) throws IOException, Stopped {
        String root = DocumentsContract.getTreeDocumentId(tree);
        List<Item> top = list(tree, root);
        List<Item> game = find(top, "default.xbe") != null ? top : null;
        for (Item item : top) {
            if (game != null) break;
            if (!item.dir) continue;
            List<Item> inside = list(tree, DocumentsContract.getDocumentId(item.uri));
            if (find(inside, "default.xbe") != null) game = inside;
        }
        if (game == null) {
            for (Item item : top)
                if (!item.dir && item.name.toLowerCase(Locale.ROOT).endsWith(".iso")) return image(item, to);
            throw new Stopped(NO_GAME);
        }
        Item xbe = find(game, "default.xbe");
        if (find(game, "data") == null) throw new Stopped(NO_GAME);

        // the disc's folders, then default.xbe; other files beside it (a mod's backups) are not the game's
        List<Item> files = new ArrayList<>();
        for (Item item : game)
            if (item.dir) collect(tree, item, safe(item.name), files, 0);
        makeFolder(to);
        File mark = new File(to, "import.part");
        boolean resume = mark.isFile() &&
                new String(Files.readAllBytes(mark.toPath()), StandardCharsets.UTF_8).equals(tree.toString());
        total = xbe.size;
        long needed = xbe.size;
        for (Item item : files) {
            total += item.size;
            File there = new File(to, item.path);
            needed += item.size - (there.isFile() ? there.length() : 0);
        }
        if (needed > to.getUsableSpace()) throw new Stopped(NO_SPACE);
        File program = new File(to, "default.xbe");
        Files.write(mark.toPath(), tree.toString().getBytes(StandardCharsets.UTF_8));
        Files.deleteIfExists(program.toPath());
        for (Item item : files) {
            File file = new File(to, item.path);
            if (resume && file.isFile() && file.length() == item.size) {
                progress(item.size);
                continue;
            }
            makeFolder(file.getParentFile());
            copy(item, file);
        }
        copy(xbe, program);
        Files.deleteIfExists(mark.toPath());
        return "";
    }

    private void collect(Uri tree, Item dir, String path, List<Item> files, int depth) throws IOException, Stopped {
        if (depth > 8) return;
        for (Item item : list(tree, DocumentsContract.getDocumentId(dir.uri))) {
            String own = path + "/" + safe(item.name);
            if (item.dir) {
                collect(tree, item, own, files, depth + 1);
            } else {
                item.path = own;
                files.add(item);
            }
        }
    }

    private List<Item> list(Uri tree, String id) throws IOException, Stopped {
        if (cancel) throw new Stopped(CANCELLED);
        List<Item> items = new ArrayList<>();
        String[] columns = {Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE,
                            Document.COLUMN_SIZE};
        try (Cursor c = resolver.query(DocumentsContract.buildChildDocumentsUriUsingTree(tree, id), columns, null, null, null)) {
            if (c == null) throw new IOException("folder not readable");
            while (c.moveToNext()) {
                Item item = new Item();
                item.uri = DocumentsContract.buildDocumentUriUsingTree(tree, c.getString(0));
                item.name = c.getString(1);
                item.dir = Document.MIME_TYPE_DIR.equals(c.getString(2));
                item.size = c.isNull(3) ? 0 : c.getLong(3);
                if (item.name != null) items.add(item);
            }
        }
        return items;
    }

    private static Item find(List<Item> items, String name) {
        for (Item item : items)
            if (item.name.equalsIgnoreCase(name)) return item;
        return null;
    }

    // a name as one part of a path: never a way out of assets
    private static String safe(String name) throws IOException {
        String s = name.replace('/', '_').replace('\\', '_');
        if (s.isEmpty() || s.equals(".") || s.equals("..")) throw new IOException("bad file name");
        return s;
    }

    private static void makeFolder(File dir) throws IOException {
        if (!dir.isDirectory() && !dir.mkdirs()) throw new IOException("cannot make " + dir);
    }

    private void progress(long bytes) {
        done += bytes;
        report(COPYING, total > 0 ? Math.min(1f, (float) ((double) done / total)) : 0, "");
    }

    private void copy(Item from, File to) throws IOException, Stopped {
        File part = new File(to.getPath() + ".part");
        boolean whole = false;
        try (InputStream in = resolver.openInputStream(from.uri); OutputStream out = new FileOutputStream(part)) {
            if (in == null) throw new IOException("not readable: " + from.name);
            byte[] buffer = new byte[1 << 20];
            long size = 0;
            for (int n; (n = in.read(buffer)) > 0;) {
                if (cancel) throw new Stopped(CANCELLED);
                out.write(buffer, 0, n);
                size += n;
                progress(n);
            }
            if (from.size > 0 && size != from.size) throw new IOException("incomplete: " + from.name);
            whole = true;
        } finally {
            if (!whole) part.delete();
        }
        Files.move(part.toPath(), to.toPath(), java.nio.file.StandardCopyOption.REPLACE_EXISTING);
    }
}
