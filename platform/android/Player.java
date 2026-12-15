package br.com.decks4all.alpha;

import android.app.Presentation;
import android.content.pm.PackageManager;
import android.hardware.display.DisplayManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.media.midi.*;
import java.io.IOException;
import android.os.Environment;
import android.view.*;
import org.libsdl.app.SDLActivity;
import java.io.File;

public final class Player extends SDLActivity {
    private Presentation screen;
    private MidiManager midi;
    private MidiDevice device;
    private MidiOutputPort port;
    private int connecting=-1;
    private static native void midiInput(byte[] data,int offset,int count);
    private static native void midiReady(boolean ready);
    private final MidiReceiver receiver=new MidiReceiver() {
        @Override public synchronized void onSend(byte[] data,int offset,int count,long time) {
            midiInput(data,offset,count);
        }
    };
    private void disconnect() {
        midiReady(false);
        if (port!=null) try { port.close(); } catch (IOException ignored) {}
        if (device!=null) try { device.close(); } catch (IOException ignored) {}
        connecting=-1; port=null; device=null;
    }
    private final MidiManager.DeviceCallback devices=new MidiManager.DeviceCallback() {
        @Override public void onDeviceAdded(MidiDeviceInfo info) {
            if (info.getType()!=MidiDeviceInfo.TYPE_USB || info.getOutputPortCount()==0 || connecting!=-1) return;
            connecting=info.getId();
            midi.openDevice(info,opened->{
                if (connecting!=info.getId() || isDestroyed()) {
                    if (opened!=null) try { opened.close(); } catch (IOException ignored) {}
                    return;
                }
                device=opened;
                if (opened!=null) port=opened.openOutputPort(0);
                if (port==null) { disconnect(); return; }
                port.connect(receiver); midiReady(true);
            },new Handler(Looper.getMainLooper()));
        }
        @Override public void onDeviceRemoved(MidiDeviceInfo info) {
            if (connecting==info.getId()) disconnect();
        }
    };
    private String audioPermission() {
        return Build.VERSION.SDK_INT>=33 ? "android.permission.READ_MEDIA_AUDIO"
                                        : "android.permission.READ_EXTERNAL_STORAGE";
    }
    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        midi=(MidiManager)getSystemService(MIDI_SERVICE);
        if (midi!=null) {
            midi.registerDeviceCallback(devices,new Handler(Looper.getMainLooper()));
            for (MidiDeviceInfo info:midi.getDevices()) devices.onDeviceAdded(info);
        }
        if (checkSelfPermission(audioPermission())!=PackageManager.PERMISSION_GRANTED)
            requestPermissions(new String[]{audioPermission()},301);
    }
    @Override protected String[] getArguments() {
        File music=Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_MUSIC);
        File privateMusic=getExternalFilesDir(Environment.DIRECTORY_MUSIC);
        if (checkSelfPermission(audioPermission())!=PackageManager.PERMISSION_GRANTED && privateMusic!=null)
            music=privateMusic;
        nativeSetenv("OD2_MUSIC",music.getAbsolutePath());
        nativeSetenv("OD2_DATA",getFilesDir().getAbsolutePath());
        return new String[0];
    }
    @Override public void onRequestPermissionsResult(int code,String[] permissions,int[] results) {
        if (code==301) {
            if (results.length>0 && results[0]==PackageManager.PERMISSION_GRANTED)
                onNativeDropFile(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_MUSIC).getAbsolutePath());
        } else super.onRequestPermissionsResult(code,permissions,results);
    }
    static native void deckSurface(Surface surface);
    static native void deckTap(float x,float y,boolean down);
    public boolean secondScreen(boolean show) {
        DisplayManager manager=(DisplayManager)getSystemService(DISPLAY_SERVICE);
        Display[] displays=manager.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION);
        if (show && displays.length==0) return false;
        runOnUiThread(()->{
            if (screen!=null) { screen.dismiss(); screen=null; }
            if (!show || isFinishing()) return;
            Presentation p=new Presentation(this,displays[0]);
            SurfaceView view=new SurfaceView(p.getContext());
            view.getHolder().addCallback(new SurfaceHolder.Callback() {
                public void surfaceCreated(SurfaceHolder h) { deckSurface(h.getSurface()); }
                public void surfaceChanged(SurfaceHolder h,int f,int w,int ht) { deckSurface(h.getSurface()); }
                public void surfaceDestroyed(SurfaceHolder h) { deckSurface(null); }
            });
            view.setOnTouchListener((v,e)->{
                int a=e.getActionMasked();
                if (a==MotionEvent.ACTION_DOWN || a==MotionEvent.ACTION_UP || a==MotionEvent.ACTION_CANCEL)
                    deckTap(e.getX()/v.getWidth(),e.getY()/v.getHeight(),a==MotionEvent.ACTION_DOWN);
                return true;
            });
            p.setContentView(view);
            try { p.show(); screen=p; } catch (WindowManager.InvalidDisplayException ignored) { deckSurface(null); }
        });
        return true;
    }
    @Override protected void onDestroy() {
        if (midi!=null) { midi.unregisterDeviceCallback(devices); disconnect(); }
        if (screen!=null) screen.dismiss();
        super.onDestroy();
    }
}
