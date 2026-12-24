package io.github.lhsync.pico;

public final class NativeBridge {
    static {
        System.loadLibrary("lhsync_pico");
    }

    private NativeBridge() {}

    public static native boolean start(String filesDir, String deviceId);

    public static native void requestStop();

    public static native void stop();

    public static native void setTestCapture(boolean enabled);

    public static native String statusJson();
}
