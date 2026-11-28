package it.smg.hu.projection;

import android.view.SurfaceView;

import androidx.annotation.Keep;

import java.nio.ByteBuffer;

import it.smg.libs.common.Log;
import it.smg.libs.omxvideocodec.OMXVideoCodec;

public class OMXVideoOutput extends VideoOutput implements VideoStats.DecoderStats /*, Runnable*/ {

    private static final String TAG = "OMXVideoOutput";
    private OMXVideoCodec videoCodec_;

    private int frameSize_;
    private boolean configured_;
    private boolean running_;

    public OMXVideoOutput(SurfaceView surfaceView){
        super(surfaceView);
        frameSize_ = getFrameSizeFromResolution();
    }

    private int getFrameSizeFromResolution(){
        switch (resolution_){
            case 1: //480p
                return 800*480;
            case 2:
                return 1280*720;
            case 3:
                return 1920*1080;
            case 4:
                return 2560*1440;
            default:
                return -1;
        }
    }

    @Keep
    @Override
    public boolean open() {
        return true;
    }

    @Keep
    @Override
    public boolean init() {
        videoCodec_ = new OMXVideoCodec(fps_);
        videoCodec_.setSurface(surfaceView_.getHolder().getSurface(), surfaceView_.getWidth(), surfaceView_.getHeight());
        videoCodec_.setLowLatency(settings_.video.decoderLowLatency());
        videoCodec_.setReleaseEarly(settings_.video.decoderReleaseEarly());
        videoCodec_.init();
        configured_ = true;
        running_ = true;
        VideoStats.instance().setDecoderStats(this);
        return true;
    }

    // synchronized with stop(): frames keep arriving on a protocol thread while the session is torn down, and
    // feeding one to the native codec stop() just deleted is a use-after-free. Feeding never blocks (it only queues).
    @Keep
    @Override
    public synchronized void write(long timestamp, ByteBuffer data) {
        VideoStats.instance().onFrame(data.limit());
        if (configured_ && running_) {
            if (Log.isVerbose()) Log.v(TAG, "video message size: " + data.limit());
            videoCodec_.mediaDecode(timestamp, data, data.limit());
        }
    }

    @Keep
    @Override
    public synchronized void stop() {
        if(Log.isInfo()) Log.i(TAG, "stop");
        VideoStats.instance().setDecoderStats(null);
        if (running_) {
            running_ = false;
            configured_ = false;
            videoCodec_.shutdown();
            if(Log.isInfo()) Log.i(TAG, "deleted");
            videoCodec_ = null;
        }
    }

    // synchronized with stop(), which deletes the native codec
    @Keep
    @Override
    public synchronized int framesWaiting() {
        return videoCodec_ != null && running_ ? videoCodec_.queuedFrames() : 0;
    }

    // synchronized with stop(), which deletes the native codec
    @Override
    public synchronized int[] takeDecoderStats() {
        return videoCodec_ != null ? videoCodec_.takeStats() : null;
    }

    @Override
    protected String tag() {
        return TAG;
    }
}
