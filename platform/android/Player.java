package br.com.decks4all.alpha;

import android.app.Presentation;
import android.content.pm.PackageManager;
import android.hardware.display.DisplayManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.hardware.*;
import android.media.midi.*;
import java.io.*;
import android.os.Environment;
import android.view.*;
import org.libsdl.app.SDLActivity;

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
    /* CARDBOARD_V1: where the head looks (no compass, so magnets in the headset do not matter) */
    private SensorManager sensors;
    static native void headPose(float x,float y,float z,float w);
    static native void screenPpm(float ppm);
    private final SensorEventListener head=new SensorEventListener() {
        private final float[] q=new float[4];
        @Override public void onSensorChanged(SensorEvent e) {
            SensorManager.getQuaternionFromVector(q,e.values);
            /* the other landscape side: turn the phone half a turn so +x is always the top edge on screen */
            if (getWindowManager().getDefaultDisplay().getRotation()==android.view.Surface.ROTATION_270) headPose(q[2],-q[1],q[0],-q[3]);
            else headPose(q[1],q[2],q[3],q[0]);
        }
        @Override public void onAccuracyChanged(Sensor s,int a) {}
    };
    /* APAD_V1: a Bluetooth pad, read here and not by SDL (see main.c). No button of it leaves the app, except Home. */
    private static native void padButton(int button,boolean down);
    private static native void padAxes(float x,float y,float rx,float ry);
    private static native void padHere(boolean here);
    private int pad=-1; private final boolean[] held=new boolean[16];
    private static boolean isPad(InputDevice d) {
        if (d==null || d.getId()<0 || d.getName().startsWith("uinput")) return false;       /* the fingerprint reader says it is a joystick */
        int s=d.getSources();
        return (s & InputDevice.SOURCE_GAMEPAD)==InputDevice.SOURCE_GAMEPAD || (s & InputDevice.SOURCE_JOYSTICK)==InputDevice.SOURCE_JOYSTICK && d.getMotionRange(MotionEvent.AXIS_X)!=null;
    }
    private void padUse(int id) {
        if (id==pad) return;
        if (pad!=-1) { padHere(false); java.util.Arrays.fill(held,false); }
        pad=id; padHere(id!=-1);
        InputDevice d=id==-1 ? null : InputDevice.getDevice(id);
        android.util.Log.i("MONOLITH","pad: "+(d==null ? "none" : d.getName()));
        if (d!=null) say(d.getName().toUpperCase(java.util.Locale.ROOT)+" CONNECTED");
    }
    private void padFind() {
        if (pad!=-1 && isPad(InputDevice.getDevice(pad))) return;
        for (int id:InputDevice.getDeviceIds()) if (isPad(InputDevice.getDevice(id))) { padUse(id); return; }
        padUse(-1);
    }
    private final android.hardware.input.InputManager.InputDeviceListener pads=new android.hardware.input.InputManager.InputDeviceListener() {
        @Override public void onInputDeviceAdded(int id) { padFind(); }
        @Override public void onInputDeviceRemoved(int id) { padFind(); }
        @Override public void onInputDeviceChanged(int id) { padFind(); }
    };
    private void padSet(int b,boolean down) { if (held[b]!=down) { held[b]=down; padButton(b,down); } }
    private static int padCode(int key) {                  /* by position, like the handheld: B_A.. of od2.h */
        switch (key) {
        case KeyEvent.KEYCODE_BUTTON_A: case KeyEvent.KEYCODE_DPAD_CENTER: return 1;
        case KeyEvent.KEYCODE_BUTTON_B: return 0;
        case KeyEvent.KEYCODE_BUTTON_X: return 3;
        case KeyEvent.KEYCODE_BUTTON_Y: return 2;
        case KeyEvent.KEYCODE_BUTTON_L1: return 4;
        case KeyEvent.KEYCODE_BUTTON_R1: return 5;
        case KeyEvent.KEYCODE_BUTTON_L2: return 6;
        case KeyEvent.KEYCODE_BUTTON_R2: return 7;
        case KeyEvent.KEYCODE_BUTTON_SELECT: case KeyEvent.KEYCODE_BACK: return 8;       /* some systems call the pad's View button Back */
        case KeyEvent.KEYCODE_BUTTON_START: case KeyEvent.KEYCODE_MENU: return 9;
        case KeyEvent.KEYCODE_BUTTON_THUMBL: return 10;
        case KeyEvent.KEYCODE_BUTTON_THUMBR: return 11;
        case KeyEvent.KEYCODE_DPAD_UP: return 12;
        case KeyEvent.KEYCODE_DPAD_DOWN: return 13;
        case KeyEvent.KEYCODE_DPAD_LEFT: return 14;
        case KeyEvent.KEYCODE_DPAD_RIGHT: return 15;
        }
        return -1;
    }
    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        if (!isPad(e.getDevice())) return super.dispatchKeyEvent(e);
        int b=padCode(e.getKeyCode()); boolean down=e.getAction()==KeyEvent.ACTION_DOWN;
        if (down && e.getRepeatCount()==0) { padUse(e.getDeviceId()); android.util.Log.i("MONOLITH","pad key "+e.getKeyCode()+" -> "+b); }
        if (b>=0 && e.getRepeatCount()==0) padSet(b,down);
        return true;
    }
    private static float first(MotionEvent e,int a,int b) { float v=e.getAxisValue(a); return v!=0 ? v : e.getAxisValue(b); }
    private boolean trigger(int b,float v) { return held[b] ? v>.25f : v>.5f; }
    @Override public boolean dispatchGenericMotionEvent(MotionEvent e) {
        if ((e.getSource() & InputDevice.SOURCE_JOYSTICK)!=InputDevice.SOURCE_JOYSTICK || !isPad(e.getDevice())) return super.dispatchGenericMotionEvent(e);
        if (e.getAction()!=MotionEvent.ACTION_MOVE) return true;
        float hx=e.getAxisValue(MotionEvent.AXIS_HAT_X), hy=e.getAxisValue(MotionEvent.AXIS_HAT_Y), x=e.getAxisValue(MotionEvent.AXIS_X), y=e.getAxisValue(MotionEvent.AXIS_Y);
        if (e.getDeviceId()!=pad) { if (Math.abs(hx)+Math.abs(hy)+Math.abs(x)+Math.abs(y)<.6f) return true; padUse(e.getDeviceId()); }
        padAxes(x,y,e.getAxisValue(MotionEvent.AXIS_Z),e.getAxisValue(MotionEvent.AXIS_RZ));
        boolean l=trigger(6,first(e,MotionEvent.AXIS_LTRIGGER,MotionEvent.AXIS_BRAKE)), r=trigger(7,first(e,MotionEvent.AXIS_RTRIGGER,MotionEvent.AXIS_GAS));
        if (l!=lt) { lt=l; padSet(6,l); } if (r!=rt) { rt=r; padSet(7,r); }          /* only on a change: a pad may send its triggers as buttons too */
        int h=(hy<-.5f?1:0)|(hy>.5f?2:0)|(hx<-.5f?4:0)|(hx>.5f?8:0);
        for (int i=0;i<4;i++) if (((h^hat)>>i&1)!=0) padSet(12+i,(h>>i&1)!=0);
        hat=h;
        return true;
    }
    private boolean lt,rt; private int hat;
    @Override protected void onResume() {
        super.onResume();
        ((android.hardware.input.InputManager)getSystemService(INPUT_SERVICE)).registerInputDeviceListener(pads,null); padFind();
        if (sensors==null) sensors=(SensorManager)getSystemService(SENSOR_SERVICE);
        Sensor s=sensors.getDefaultSensor(Sensor.TYPE_GAME_ROTATION_VECTOR);
        if (s==null) s=sensors.getDefaultSensor(Sensor.TYPE_ROTATION_VECTOR);
        if (s!=null) sensors.registerListener(head,s,8000);
        android.util.DisplayMetrics d=new android.util.DisplayMetrics();
        getWindowManager().getDefaultDisplay().getRealMetrics(d);
        screenPpm((d.xdpi+d.ydpi)/2/25.4f);
        if (wifi==null) {                                   /* ROOM_V1: without this the phone naps between packets and the sound of the room comes in lumps */
            android.net.wifi.WifiManager m=(android.net.wifi.WifiManager)getApplicationContext().getSystemService(WIFI_SERVICE);
            if (m!=null) { wifi=m.createWifiLock(Build.VERSION.SDK_INT>=29 ? android.net.wifi.WifiManager.WIFI_MODE_FULL_LOW_LATENCY : android.net.wifi.WifiManager.WIFI_MODE_FULL_HIGH_PERF,"monolith:room"); wifi.setReferenceCounted(false); }
        }
        if (wifi!=null) wifi.acquire();
    }
    private android.net.wifi.WifiManager.WifiLock wifi;
    @Override protected void onPause() {
        ((android.hardware.input.InputManager)getSystemService(INPUT_SERVICE)).unregisterInputDeviceListener(pads);
        if (pad!=-1) { padHere(false); java.util.Arrays.fill(held,false); pad=-1; lt=rt=false; hat=0; }     /* nothing stays pressed while we are away */
        if (sensors!=null) sensors.unregisterListener(head);
        if (wifi!=null) wifi.release();
        super.onPause();
    }
    /* drum kits, pictures and a demo song travel inside the APK as files */
    private void unpack(String from,File to) throws IOException {
        String[] in=getAssets().list(from);
        if (in!=null && in.length>0) { to.mkdirs(); for (String n:in) unpack(from+"/"+n,new File(to,n)); return; }
        if (to.exists()) return;
        File part=new File(to.getPath()+".part");
        try (InputStream i=getAssets().open(from); OutputStream o=new FileOutputStream(part)) {
            byte[] b=new byte[65536]; int n;
            while ((n=i.read(b))>0) o.write(b,0,n);
        }
        part.renameTo(to);
    }
    private void unpackAll(File music) {
        File mark=new File(getFilesDir(),"unpacked");
        try {
            long v=getPackageManager().getPackageInfo(getPackageName(),0).lastUpdateTime;
            if (mark.lastModified()/1000==v/1000) return;
            unpack("files",getFilesDir());
            if (music!=null) unpack("music",music);
            new FileOutputStream(mark).close(); mark.setLastModified(v);
        } catch (Exception e) { android.util.Log.e("MONOLITH","unpack",e); }
    }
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
    private static boolean hasSongs(File dir,int depth) {
        File[] in=dir==null || depth>4 ? null : dir.listFiles();
        if (in==null) return false;
        for (File f:in) if (f.isFile() && f.getName().toLowerCase(java.util.Locale.ROOT).matches(".*\\.(mp3|flac|wav|ogg|m4a|aiff?|opus|aac)")) return true;
        for (File f:in) if (f.isDirectory() && !f.getName().startsWith(".") && hasSongs(f,depth+1)) return true;
        return false;
    }
    @Override protected String[] getArguments() {
        File music=Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_MUSIC);
        File privateMusic=getExternalFilesDir(Environment.DIRECTORY_MUSIC);
        if (checkSelfPermission(audioPermission())!=PackageManager.PERMISSION_GRANTED && privateMusic!=null)
            music=privateMusic;
        unpackAll(privateMusic);
        if (privateMusic!=null) {
            nativeSetenv("OD2_MUSIC2",privateMusic.getAbsolutePath());
            if (!hasSongs(music,0)) music=privateMusic;      /* a Music folder with other things in it hid the app's songs */
        }
        nativeSetenv("OD2_KITS",getFilesDir().getAbsolutePath());
        nativeSetenv("OD2_MUSIC",music.getAbsolutePath());
        nativeSetenv("OD2_DATA",getFilesDir().getAbsolutePath());
        return new String[0];
    }
    @Override public void onRequestPermissionsResult(int code,String[] permissions,int[] results) {
        if (code==301) {
            File shared=Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_MUSIC);
            if (results.length>0 && results[0]==PackageManager.PERMISSION_GRANTED && hasSongs(shared,0)) onNativeDropFile(shared.getAbsolutePath());
        } else super.onRequestPermissionsResult(code,permissions,results);
    }
    /* ADDSONGS_V1: called from C. The picker opens on the phone's audio; the songs are copied into the app's own Music folder */
    public void addSongs() {
        runOnUiThread(()->{
            android.content.Intent i=new android.content.Intent(android.content.Intent.ACTION_OPEN_DOCUMENT);
            i.addCategory(android.content.Intent.CATEGORY_OPENABLE);
            i.setType("audio/*"); i.putExtra(android.content.Intent.EXTRA_ALLOW_MULTIPLE,true);
            try { startActivityForResult(i,302); }
            catch (android.content.ActivityNotFoundException e) { say("NO FILE PICKER ON THIS PHONE"); }
        });
    }
    private void say(String s) { runOnUiThread(()->android.widget.Toast.makeText(this,s,android.widget.Toast.LENGTH_LONG).show()); }
    private String songName(android.net.Uri u) {
        String n=null;
        try (android.database.Cursor c=getContentResolver().query(u,new String[]{android.provider.OpenableColumns.DISPLAY_NAME},null,null,null)) {
            if (c!=null && c.moveToFirst()) n=c.getString(0);
        } catch (RuntimeException ignored) {}
        if (n==null || n.isEmpty()) n="song-"+Integer.toHexString(u.hashCode())+".mp3";
        n=n.replaceAll("[\\\\/:*?\"<>|\\p{Cntrl}]","_");
        return n.startsWith(".") ? "_"+n : n;
    }
    @Override protected void onActivityResult(int code,int result,android.content.Intent data) {
        if (code!=302) { super.onActivityResult(code,result,data); return; }
        File dir=getExternalFilesDir(Environment.DIRECTORY_MUSIC);
        if (result!=RESULT_OK || data==null || dir==null) return;
        java.util.ArrayList<android.net.Uri> in=new java.util.ArrayList<>();
        android.content.ClipData many=data.getClipData();
        if (many!=null) for (int k=0;k<many.getItemCount();k++) in.add(many.getItemAt(k).getUri());
        else if (data.getData()!=null) in.add(data.getData());
        if (in.isEmpty()) return;
        say("ADDING "+in.size()+(in.size()==1?" SONG...":" SONGS..."));
        new Thread(()->{
            int bad=0; dir.mkdirs();
            for (android.net.Uri u:in) {
                File to=new File(dir,songName(u)), part=new File(to.getPath()+".part");
                if (to.exists()) continue;
                try (InputStream i=getContentResolver().openInputStream(u); OutputStream o=new FileOutputStream(part)) {
                    byte[] b=new byte[65536]; int n;
                    while ((n=i.read(b))>0) o.write(b,0,n);
                } catch (Exception e) { android.util.Log.e("MONOLITH","add song",e); part.delete(); bad++; continue; }
                if (!part.renameTo(to)) { part.delete(); bad++; }
            }
            if (bad>0) say(bad+" COULD NOT BE ADDED");
            if (bad<in.size()) onNativeDropFile(dir.getAbsolutePath());
        },"add songs").start();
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
