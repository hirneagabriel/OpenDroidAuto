package it.smg.libs.aasdk.projection;

import androidx.annotation.Keep;

public abstract class InputDevice implements IInputDevice {
    private static final String TAG = "InputDevice";

    public InputDevice(){
        handle_ = nativeSetup();
    }

    static {
        nativeInit();
    }

    // synchronized with the send methods: touches and car buttons come from the main thread while the session is
    // deleted on the stop thread, and sending through a deleted native object is a use-after-free
    @Override
    public synchronized void delete() {
        if (handle_ != 0) {
            nativeDelete();
            handle_ = 0;
        }
    }

    protected synchronized void sendTouchEvent(int action, int index, TouchAction[] actions) {
        if (handle_ != 0) nativeSendTouchEvent(action, index, actions);
    }

    protected synchronized void sendButtonEvent(int action, int code) {
        if (handle_ != 0) nativeSendButtonEvent(action, code);
    }

    private native void nativeSendTouchEvent(int action, int index, TouchAction[] actions);
    private native void nativeSendButtonEvent(int action, int code);
    private native long nativeSetup();
    private native void nativeDelete();
    private static native void nativeInit();

    @Keep
    private long handle_;
}
