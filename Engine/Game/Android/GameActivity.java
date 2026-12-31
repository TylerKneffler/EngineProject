package engine.game;

import android.content.pm.ApplicationInfo;

import org.libsdl.app.SDLActivity;

// The app's one screen: SDL's, with the engine's game in it (libGame.so holds SDL too).
public class GameActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] { "Game" };
    }

    // adb shell am start -n <app id>/engine.game.GameActivity --esa arguments "ENGINE_PERF_OVERLAY=1,--scene,..."
    // Any app may start this one, so only a test build listens.
    @Override
    protected String[] getArguments() {
        boolean test = (getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0;
        String[] arguments = test ? getIntent().getStringArrayExtra("arguments") : null;
        return arguments != null ? arguments : new String[0];
    }
}
