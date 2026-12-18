package io.github.illum1nerdi.miasma;

import android.app.Presentation;
import android.content.Context;
import android.content.Intent;
import android.hardware.display.DisplayManager;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Display;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

// SDL3's activity, which starts the game's SDL_main in libmain.so (runtime/linux/main.cpp). The game code library
// (libCastlevania_code.so) is loaded by the runtime itself once it has found the game's files.
//
// A second screen (a dual-screen handheld's lower one, or any display Android offers for a presentation): a surface
// filling it, handed to libmain (common/second_screen.cpp), which draws the map or the last enemy struck on it. A tap
// on it switches between the two.
public class GameActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] {"SDL3", "main"};
    }

    static native void secondSurface(Object surface, int width, int height, float density);
    static native void secondTap(float x, float y);

    // the launcher's Game files page (launcher.cpp): the player's copy of the game, a folder or a disc image
    void pickGame(boolean folder, String assets) {
        GameImport.pick(this, folder, assets);
    }

    void stopImport() {
        GameImport.stop();
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        if (request == GameImport.REQUEST) GameImport.picked(this, result, data);
        else super.onActivityResult(request, result, data);
    }

    private DisplayManager displays;
    private SecondScreen second;

    private final DisplayManager.DisplayListener listener = new DisplayManager.DisplayListener() {
        @Override public void onDisplayAdded(int id) { showSecond(); }
        @Override public void onDisplayRemoved(int id) {
            if (second != null && second.getDisplay().getDisplayId() == id) hideSecond();
            showSecond();
        }
        @Override public void onDisplayChanged(int id) {}
    };

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        displays = (DisplayManager) getSystemService(Context.DISPLAY_SERVICE);
        displays.registerDisplayListener(listener, new Handler(Looper.getMainLooper()));
    }

    @Override
    protected void onResume() {
        super.onResume();
        showSecond();
    }

    @Override
    protected void onDestroy() {
        if (displays != null) displays.unregisterDisplayListener(listener);
        hideSecond();
        super.onDestroy();
    }

    // the first display offered for a presentation that is not the one the game is on
    private void showSecond() {
        if (second != null || displays == null || isFinishing()) return;
        int own = getWindowManager().getDefaultDisplay().getDisplayId();
        for (Display d : displays.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION)) {
            if (d.getDisplayId() == own) continue;
            try {
                second = new SecondScreen(this, d);
                second.show();
            } catch (WindowManager.InvalidDisplayException e) {
                second = null;
            }
            return;
        }
    }

    private void hideSecond() {
        if (second == null) return;
        second.dismiss();
        second = null;
        try {
            secondSurface(null, 0, 0, 1);
        } catch (UnsatisfiedLinkError e) {
            // libmain not loaded (SDL could not start)
        }
    }

    static class SecondScreen extends Presentation implements SurfaceHolder.Callback {
        SecondScreen(Context context, Display display) {
            super(context, display);
        }

        @Override
        protected void onCreate(Bundle state) {
            super.onCreate(state);
            SurfaceView view = new SurfaceView(getContext());
            view.getHolder().addCallback(this);
            view.setOnTouchListener((v, e) -> {
                if (e.getActionMasked() == MotionEvent.ACTION_DOWN) secondTap(e.getX(), e.getY());
                return true;
            });
            setContentView(view);
        }

        @Override public void surfaceCreated(SurfaceHolder holder) {}

        @Override
        public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
            secondSurface(holder.getSurface(), width, height, getResources().getDisplayMetrics().density);
        }

        @Override
        public void surfaceDestroyed(SurfaceHolder holder) {
            secondSurface(null, 0, 0, 1);
        }
    }
}
