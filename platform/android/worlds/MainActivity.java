package com.monton.monolith;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.util.DisplayMetrics;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import android.webkit.ConsoleMessage;
import android.webkit.JavascriptInterface;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import java.io.IOException;
import java.util.Collections;
import java.util.Locale;

/** Shows the bundled MONOLITH page, forwards the Xbox control and turns the screen for Cardboard. */
public class MainActivity extends Activity {
    private static final String HOST = "appassets.androidplatform.net"; // https, so the motion sensor is allowed
    private static final int PICK = 1;
    private static final int[] KEYS = { // standard gamepad order
        KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_BUTTON_Y,
        KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_BUTTON_R1, KeyEvent.KEYCODE_BUTTON_L2, KeyEvent.KEYCODE_BUTTON_R2,
        KeyEvent.KEYCODE_BUTTON_SELECT, KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_BUTTON_THUMBL, KeyEvent.KEYCODE_BUTTON_THUMBR,
        KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT };

    private WebView web;
    private ValueCallback<Uri[]> picking;
    private final boolean[] keys = new boolean[KEYS.length];   // from key events
    private final boolean[] analog = new boolean[KEYS.length]; // triggers and d-pad that arrive as axes
    private final float[] axes = new float[4];

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (Build.VERSION.SDK_INT >= 28) try { // draw beside the camera hole
            WindowManager.LayoutParams p = getWindow().getAttributes();
            WindowManager.LayoutParams.class.getField("layoutInDisplayCutoutMode").setInt(p, 1);
            getWindow().setAttributes(p);
        } catch (Exception ignored) { }

        web = new WebView(this);
        web.setBackgroundColor(Color.BLACK);
        web.setFocusableInTouchMode(true);
        WebSettings s = web.getSettings();
        s.setJavaScriptEnabled(true);
        s.setDomStorageEnabled(true);
        s.setMediaPlaybackRequiresUserGesture(false);
        s.setAllowFileAccess(false);
        s.setTextZoom(100);
        web.addJavascriptInterface(new Bridge(), "MonolithApp");
        web.setWebViewClient(new Files());
        web.setWebChromeClient(new Chrome());
        setContentView(web);
        hideBars();

        DisplayMetrics d = getResources().getDisplayMetrics();
        float ppm = (d.xdpi + d.ydpi) / 2 / 25.4f / d.density;
        if (!(ppm > 4 && ppm < 9)) ppm = 6.3f; // some phones report nonsense
        web.loadUrl(String.format(Locale.US, "https://%s/index.html?ppm=%.3f", HOST, ppm));
    }

    private void hideBars() {
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
            | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
            | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }

    @Override public void onWindowFocusChanged(boolean has) { super.onWindowFocusChanged(has); if (has) hideBars(); }
    @Override protected void onPause() { super.onPause(); web.onPause(); }
    @Override protected void onResume() { super.onResume(); web.onResume(); }
    @Override protected void onDestroy() { web.destroy(); super.onDestroy(); }

    @Override public void onBackPressed() {
        web.evaluateJavascript("self.monolithBack ? monolithBack() : false", new ValueCallback<String>() {
            @Override public void onReceiveValue(String used) { if (!"true".equals(used)) moveTaskToBack(true); }
        });
    }

    // ---- Xbox control ----
    private static boolean isPad(int source) {
        return (source & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
            || (source & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
    }

    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        InputDevice dev = e.getDevice();
        if (isPad(e.getSource()) || (dev != null && isPad(dev.getSources()))) {
            for (int i = 0; i < KEYS.length; i++) if (KEYS[i] == e.getKeyCode()) {
                boolean down = e.getAction() == KeyEvent.ACTION_DOWN;
                if (keys[i] != down) { keys[i] = down; sendPad(); }
                return true;
            }
            // B can also arrive as BACK: Android adds it when nobody used the button
            if (e.getKeyCode() == KeyEvent.KEYCODE_BACK && (e.getFlags() & KeyEvent.FLAG_FALLBACK) != 0) return true;
        }
        return super.dispatchKeyEvent(e);
    }

    @Override public boolean dispatchGenericMotionEvent(MotionEvent e) {
        if (!isPad(e.getSource()) || e.getAction() != MotionEvent.ACTION_MOVE) return super.dispatchGenericMotionEvent(e);
        axes[0] = e.getAxisValue(MotionEvent.AXIS_X);
        axes[1] = e.getAxisValue(MotionEvent.AXIS_Y);
        axes[2] = e.getAxisValue(MotionEvent.AXIS_Z);
        axes[3] = e.getAxisValue(MotionEvent.AXIS_RZ);
        float hx = e.getAxisValue(MotionEvent.AXIS_HAT_X), hy = e.getAxisValue(MotionEvent.AXIS_HAT_Y);
        analog[6] = Math.max(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE)) > .4f;
        analog[7] = Math.max(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS)) > .4f;
        analog[12] = hy < -.5f; analog[13] = hy > .5f; analog[14] = hx < -.5f; analog[15] = hx > .5f;
        sendPad();
        return true;
    }

    private void sendPad() {
        StringBuilder b = new StringBuilder();
        for (int i = 0; i < KEYS.length; i++) b.append(keys[i] || analog[i] ? '1' : '0');
        web.evaluateJavascript(String.format(Locale.US, "self.monolithPad&&monolithPad([%.3f,%.3f,%.3f,%.3f],'%s')",
            axes[0], axes[1], axes[2], axes[3], b), null);
    }

    // ---- page ----
    private class Bridge {
        @JavascriptInterface public void landscape(final boolean on) {
            runOnUiThread(new Runnable() { @Override public void run() {
                setRequestedOrientation(on ? ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE : ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED);
            } });
        }
    }

    private class Files extends WebViewClient {
        @Override public WebResourceResponse shouldInterceptRequest(WebView v, WebResourceRequest r) {
            Uri u = r.getUrl();
            if ("blob".equals(u.getScheme()) || "data".equals(u.getScheme())) return null;
            String p = u.getPath() == null ? "" : u.getPath();
            if (HOST.equals(u.getHost()) && !p.contains("..")) try {
                String type = p.endsWith(".html") ? "text/html" : p.endsWith(".js") ? "text/javascript"
                    : p.endsWith(".mp3") ? "audio/mpeg" : p.endsWith(".woff2") ? "font/woff2" : "application/octet-stream";
                return new WebResourceResponse(type, type.startsWith("text") ? "utf-8" : null, getAssets().open("web" + p));
            } catch (IOException ignored) { }
            return new WebResourceResponse("text/plain", "utf-8", 404, "Not found", Collections.<String, String>emptyMap(), null);
        }
        // API 24 method; android.jar 23 does not know it, so no @Override
        public boolean shouldOverrideUrlLoading(WebView v, WebResourceRequest r) { return true; }
    }

    private class Chrome extends WebChromeClient {
        @Override public boolean onConsoleMessage(ConsoleMessage m) {
            android.util.Log.i("MONOLITH", m.message() + " @" + m.lineNumber());
            return true;
        }
        @Override public boolean onShowFileChooser(WebView v, ValueCallback<Uri[]> done, FileChooserParams p) {
            if (picking != null) picking.onReceiveValue(null);
            picking = done;
            try { startActivityForResult(p.createIntent(), PICK); }
            catch (Exception e) { picking = null; return false; }
            return true;
        }
    }

    @Override protected void onActivityResult(int code, int result, Intent data) {
        if (code != PICK || picking == null) return;
        picking.onReceiveValue(WebChromeClient.FileChooserParams.parseResult(result, data));
        picking = null;
    }
}
