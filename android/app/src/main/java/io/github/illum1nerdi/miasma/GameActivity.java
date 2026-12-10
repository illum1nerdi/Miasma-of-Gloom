package io.github.illum1nerdi.miasma;

import org.libsdl.app.SDLActivity;

// SDL3's activity, which starts the game's SDL_main in libmain.so (runtime/linux/main.cpp). The game code library
// (libCastlevania_code.so) is loaded by the runtime itself once it has found the game's files.
public class GameActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] {"c++_shared", "SDL3", "main"};
    }
}
